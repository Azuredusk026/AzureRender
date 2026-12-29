"""Discard redundant source-cache payloads, preserving canonical mounted inputs."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import struct
import time

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.maintenance"

from .artifact_maintenance import real_path,write_json,active_processes,tracked_paths,digest,maintenance_lock


def identity(path):
    stat=path.stat()
    return [stat.st_size,stat.st_mtime_ns,stat.st_ino,stat.st_dev]


class ZstdDecoder:
    def __init__(self, library):
        dll = ctypes.CDLL(str(real_path(library)))
        self.content_size = dll.ZSTD_getFrameContentSize
        self.content_size.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        self.content_size.restype = ctypes.c_uint64
        self.frame_size = dll.ZSTD_findFrameCompressedSize
        self.frame_size.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        self.frame_size.restype = ctypes.c_size_t
        self.decompress = dll.ZSTD_decompress
        self.decompress.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
        self.decompress.restype = ctypes.c_size_t

    def decode(self, frame, source_bytes):
        size = len(frame)
        if (size < 6 or frame[:4] != b'\x28\xb5\x2f\xfd' or not frame[4] & 4
                or self.content_size(frame, size) != source_bytes or self.frame_size(frame, size) != size):
            raise ValueError('Invalid checksummed cache frame')
        if not frame[4] & 32:
            base = 1 << (10 + (frame[5] >> 3))
            if base + base // 8 * (frame[5] & 7) > 256*1024*1024:
                raise ValueError('Cache frame window exceeds the runtime limit')
        output = ctypes.create_string_buffer(source_bytes)
        if self.decompress(output, source_bytes, frame, size) != source_bytes:
            raise ValueError('Invalid compressed cache payload')
        return output


def payload_digest(path,deadline, *, decoder=None):
    before=identity(path)
    with path.open('rb') as stream:
        header=stream.read(24)
        if len(header)!=24 or header[:8] not in (b'AZCACHE1', b'AZCACHE2'):
            raise ValueError('Invalid generated cache header')
        fingerprint, source_bytes = struct.unpack_from('<QQ', header, 8)
        if not path.stem.isdecimal() or int(path.stem)!=fingerprint:
            raise ValueError('Cache fingerprint differs from its file name')
        method, payload_bytes = 0, source_bytes
        if header[:8] == b'AZCACHE2':
            extension = stream.read(16)
            if len(extension) != 16 or not 64*1024 <= source_bytes <= 256*1024*1024:
                raise ValueError('Invalid generated cache header')
            payload_bytes, method = struct.unpack('<QQ', extension)
            if method not in (0, 1) or (method == 0 and payload_bytes != source_bytes):
                raise ValueError('Invalid generated cache header')
            header += extension
        if before[0] - len(header) != payload_bytes:
            raise ValueError('Invalid generated cache header')
        h = hashlib.sha256()
        if method:
            if decoder is None:
                raise ValueError('Compressed cache payload requires a decoder')
            if not 0 < payload_bytes < source_bytes:
                raise ValueError('Invalid compressed cache length')
            h.update(decoder.decode(stream.read(payload_bytes), source_bytes))
        else:
            for block in iter(lambda:stream.read(1024*1024),b''):
                if time.monotonic()>deadline:raise TimeoutError('Cache maintenance time budget reached')
                h.update(block)
        if time.monotonic()>deadline:raise TimeoutError('Cache maintenance time budget reached')
    if identity(path)!=before:raise ValueError('Cache changed during inspection')
    return header.hex(),h.hexdigest(),before


def _clean(engine,catalog,lock,*,apply=False,limit_bytes=None,seconds=None,busy=None,tracked=None, stop=None, decoder=None):
    if limit_bytes is not None and limit_bytes <= 0:
        raise ValueError('Expected a positive caller limit')
    if seconds is not None and seconds <= 0:
        raise ValueError('Expected a positive caller timeout')
    start=time.monotonic();deadline=start+seconds if seconds is not None else float('inf')
    if limit_bytes is None:
        limit_bytes = float('inf')
    engine=real_path(engine);build=engine/'build';catalog=real_path(catalog);lock=real_path(lock)
    info=json.loads(catalog.read_text(encoding='utf-8'));root=real_path(info['root'])
    if root.parent!=build/'runs' or not root.is_dir():raise ValueError('Expected a direct historical task root')
    from .artifact_maintenance import input_protected, removal_guard
    if input_protected(build, root):
        return dict(status='protected-input', items=[], root=str(root), logicalBytes=0)
    lock_identity=identity(lock)
    frozen=json.loads(lock.read_text(encoding='utf-8'))['project']
    projects=[real_path(p) for p in frozen if p.endswith('.azureproject')]
    if not projects:raise ValueError('Current mounted project input lock is required')
    protected=[p.parent/'.azure/cache' for p in projects]
    canonical={}
    for name,sha in frozen.items():
        path=real_path(name)
        if path.is_file() and path.suffix!='.azcache':canonical.setdefault(sha,path)
    busy=active_processes(engine) if busy is None else busy
    from .artifact_activity import occupied
    busy = occupied(busy, root.name)
    if busy:return dict(status='deferred-active-work',items=[],activeProcesses=busy)
    tracked=tracked_paths(engine) if tracked is None else tracked
    progress_path=build/'maintenance'/(catalog.stem+'-proofs.json')
    progress=json.loads(progress_path.read_text(encoding='utf-8')) if progress_path.exists() else {}
    verified_sources={};items=[];bytes_removed=0;reused=0;unknown=0;budget_skipped=0
    import shutil
    free_before=shutil.disk_usage(engine).free
    for row in sorted(info['items'],key=lambda r:r['bytes'],reverse=True):
        if time.monotonic()>=deadline or bytes_removed>=limit_bytes:break
        if type(row['bytes']) is not int or row['bytes']<0:raise ValueError('Invalid cache catalog size')
        if row['bytes']>limit_bytes-bytes_removed:
            budget_skipped+=1;continue
        path=real_path(row['path'])
        if root not in path.parents or path.suffix!='.azcache' or '.azure' not in path.parts:raise ValueError('Unexpected cache target')
        azure=next(p for p in path.parents if p.name=='.azure')
        if path.parent.parent!=azure/'cache':raise ValueError('Expected .azure/cache/<asset-id>/<fingerprint>.azcache')
        if str(path) in frozen or any(p==path or p in path.parents for p in protected) or (tracked.protects(path) if hasattr(tracked, 'protects') else path in tracked) or input_protected(engine/'build',path) or not path.is_file():continue
        if any((p/'.git').exists() for p in path.parents if p==root or root in p.parents):raise ValueError('Nested Git worktree is protected')
        current=identity(path)
        if current[0]>limit_bytes-bytes_removed:
            budget_skipped+=1;continue
        if time.time()-path.stat().st_mtime<86400:continue
        previous=progress.get(str(path))
        reason = previous.get('reason') if previous else None
        if (previous and previous['identity']==current and previous.get('unmatched')
                and (reason!='Invalid generated cache header' or previous.get('formatVersion')==2)
                and (reason!='Compressed cache payload requires a decoder' or decoder is None)):
            reused+=1;continue
        try:header,sha,current=payload_digest(path,deadline,decoder=decoder)
        except TimeoutError:break
        except ValueError as error:
            progress[str(path)]=dict(identity=current,unmatched=True,reason=str(error),formatVersion=2);continue
        source=canonical.get(sha)
        if not source:
            progress[str(path)]=dict(identity=current,unmatched=True,payloadSha256=sha);unknown+=1;continue
        if str(source) not in verified_sources:
            before=identity(source)
            if digest(source)!=sha or identity(source)!=before:raise ValueError('Frozen canonical source differs')
            verified_sources[str(source)]=before
        if identity(source)!=verified_sources[str(source)] or identity(path)!=current:raise ValueError('Source/cache changed before removal')
        if bytes_removed+current[0]>limit_bytes:continue
        item=dict(path=str(path),bytes=current[0],headerHex=header,canonicalSource=str(source),payloadSha256=sha,sourceIdentity=verified_sources[str(source)],cacheIdentity=current,applied=False)
        items.append(item)
        # Persist the exact file and surviving source before mutation.
        write_json(build/'maintenance'/'cache-cleanup-current-batch.json',dict(items=items[-10:],inputLock=str(lock)))
        if apply:
            if stop is not None and stop():
                items.pop()
                break
            with removal_guard(build, path) as available:
                if not available:
                    items.pop()
                    continue
                if identity(source)!=verified_sources[str(source)] or identity(lock)!=lock_identity or identity(path)!=current:
                    raise ValueError('Source, lock or cache changed before removal')
                real_path(path).unlink();item['applied']=True
        bytes_removed+=current[0]
        if len(items)%10==0:write_json(progress_path,progress)
    write_json(progress_path,progress)
    result=dict(status='completed' if apply else 'preview',applied=apply,items=items,
                logicalBytes=bytes_removed,volumeFreedBytes=shutil.disk_usage(engine).free-free_before,
                unmatched=unknown,reusedUnmatchedProofs=reused,canonicalSourcesVerified=len(verified_sources),
                skippedForRemainingBudget=budget_skipped,
                sourceLock=str(lock),catalog=str(catalog),wholeRunBackupCreated=False,externalStorageUsed=False,
                seconds=time.monotonic()-start)
    write_json(build/'maintenance'/'cache-cleanup-latest.json',result)
    return result


def clean(engine,catalog,lock,**kwargs):
    with maintenance_lock(Path(engine)/'build'):
        return _clean(engine,catalog,lock,**kwargs)


def main():
    parser=argparse.ArgumentParser(__doc__)
    parser.add_argument('--catalog',type=Path,required=True);parser.add_argument('--lock',type=Path,required=True)
    parser.add_argument('--apply',action='store_true');parser.add_argument('--gib',type=float);parser.add_argument('--seconds',type=float)
    parser.add_argument('--zstd-library',type=Path,help='Use a project-supplied zstd library to verify compressed source caches')
    args=parser.parse_args()
    try:
        decoder=ZstdDecoder(args.zstd_library) if args.zstd_library else None
        result=clean(Path(__file__).resolve().parents[3],args.catalog,args.lock,apply=args.apply,limit_bytes=None if args.gib is None else int(args.gib*2**30),seconds=args.seconds,decoder=decoder)
        print(json.dumps({k:v for k,v in result.items() if k!='items'}|dict(files=len(result['items'])),ensure_ascii=False,indent=2))
    except (OSError,ValueError) as error:parser.exit(2,str(error)+'\n')


if __name__=='__main__':main()
