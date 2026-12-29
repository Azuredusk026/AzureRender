"""Indexed, bounded lifecycle for generated task directories."""
import argparse

if not __package__:
    import sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.maintenance"

from . import artifact_activity as activity
from contextlib import contextmanager
import hashlib
import json
import os
import re
from pathlib import Path, PurePosixPath
import shutil
import sqlite3
import stat
import subprocess
import time
import uuid
import zipfile

from .artifact_cleanup import inspect_tree, is_link, remove_artifact, TrackedPaths

GIB = 2**30
POLICY = dict(retentionDays=1, maximumBatch=10,
              recoveryDays=7, evidenceDays=30, evidenceBytes=8*2**20,
              staleActiveDays=3, keepTtlDays=14, historicalRetentionDays=7,
              coldRoot=str(Path(__file__).resolve().parents[3]/'build/archives/managed'))
DRIFT_ERRORS = frozenset({
    'Task changed after recovery verification',
    'Task differs from sealed content; resume and close again',
})


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024*1024), b''):
            value.update(block)
    return value.hexdigest()


def real_path(path):
    path = Path(path).absolute()
    if '..' in path.parts:
        raise ValueError('Parent traversal is outside the artifact path contract')
    for item in (path, *path.parents):
        if (item.exists() or item.is_symlink()) and is_link(item):
            raise ValueError('Link/reparse point: '+str(item))
    return path.resolve()


def run_path(build, name):
    import re
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]*', name):
        raise ValueError('Expected a direct task directory name')
    return real_path(real_path(build)/'runs'/name)


def metadata(build):
    return real_path(real_path(build)/'maintenance')


def write_json(path, value):
    path = real_path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = real_path(path.with_name(path.name+'.tmp-'+str(os.getpid())))
    temporary.write_text(json.dumps(value, indent=2, ensure_ascii=False)+'\n', encoding='utf-8')
    for attempt in range(6):
        try:
            os.replace(temporary, path)
            return
        except PermissionError:
            if attempt == 5:
                raise
            time.sleep(.015 * (2**attempt))


@contextmanager
def database(build, write=False):
    path = real_path(metadata(build)/'artifact-index.sqlite3')
    if not write and not path.exists():
        yield None
        return
    if write:
        path.parent.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(str(path) if write else path.as_uri()+'?mode=ro', uri=not write, timeout=2)
    try:
        if write:
            db.execute('CREATE TABLE IF NOT EXISTS runs(name TEXT PRIMARY KEY, data TEXT NOT NULL)')
        yield db
        if write:
            db.commit()
    finally:
        db.close()


def rows(db):
    return {name: json.loads(data) for name, data in db.execute('SELECT name,data FROM runs')} if db else {}


def save(db, name, value):
    db.execute('INSERT OR REPLACE INTO runs VALUES (?,?)', (name, json.dumps(value)))


def reservation(records):
    return sum(r['reservedBytes'] for r in records.values() if r['status'] != 'released')


def pool_budget(build, *, run=None, used=0, planned=0):
    with database(build) as db:
        records = rows(db)
    return indexed_budget(records, run, used, planned)


def indexed_budget(records, run, used, planned):
    current = records.get(Path(run).name) if run else None
    total = reservation(records)
    increment = max(0, used+planned-current['reservedBytes']) if current else (planned if run is None else 0)
    reasons = []
    if current and current['status'] != 'active':
        reasons.append('managed-run-closed-use-resume')
    return dict(allowed=not reasons, reasons=reasons, reservedBytes=total,
                projectedBytes=total+increment, limitBytes=None)


def reserve_write(build, run, used, planned):
    name = Path(run).name
    with database(build) as db:
        records = rows(db)
    result = indexed_budget(records, run, used, planned)
    current = records.get(name)
    if not result['allowed'] or current is None or used+planned <= current['reservedBytes']:
        return result
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        records = rows(db);record = records[Path(run).name]
        total = reservation(records)
        projected = total+max(0, used+planned-record['reservedBytes'])
        if record['status'] != 'active':
            return dict(allowed=False, reasons=['managed-run-closed-use-resume'], reservedBytes=total,
                        projectedBytes=projected, limitBytes=None)
        record['reservedBytes'] = max(record['reservedBytes'], used+planned)
        save(db, Path(run).name, record)
    return dict(allowed=True, reasons=[], reservedBytes=projected, projectedBytes=projected, limitBytes=None)


def check_release_claims(records, names):
    for name in activity.input_chain(records, names):
        if records.get(name, {}).get('status') in ('releasing', 'blocked-release'):
            raise ValueError('Task is held for removal: ' + name)


def create_run(build, path, budget, inputs=(), *, retention_days=1, retain_recovery=False):
    path = run_path(build, Path(path).name)
    if path.exists():
        raise ValueError('Task already exists')
    if retention_days not in (1,3,7):raise ValueError('Retention must be 1, 3 or 7 days')
    dependencies = [run_path(build, name).name for name in inputs]
    if any(not run_path(build, name).is_dir() for name in dependencies):
        raise ValueError('Input task is absent; restore it first')
    planned = budget['plannedBytes']
    if type(planned) is not int or planned < 0:
        raise ValueError('Invalid task reservation')
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        records = rows(db)
        check_release_claims(records, [path.name, *dependencies])
        if '-room-tier-' in path.name and activity.coordination(build):
            slots = sum('-room-tier-' in key and row['status'] != 'released'
                        for key, row in records.items())
            if slots >= 12:
                raise ValueError('Room tier run limit reached; reuse the publication run')
        if any(not run_path(build, name).is_dir() for name in dependencies):
            raise ValueError('Input task disappeared before reservation')
        path.mkdir()
        write_json(path/'budget.json', dict(budget, managedIndexVersion=1))
        save(db, path.name, dict(status='active', created=time.time(), reservedBytes=planned,
                                inputs=dependencies, archive=None, blocked=None, generation=1,
                                retentionDays=retention_days,retainRecovery=bool(retain_recovery)))


def inventory(path):
    path = real_path(path)
    files, directories, total = {}, [], 0
    def fail(error):
        raise error

    for current, dirs, names in os.walk(path, followlinks=False, onerror=fail):
        folder = real_path(Path(current))
        for name in dirs:
            child = folder / name
            if is_link(child):
                raise ValueError('Link/reparse point: '+str(child))
            if name == '.git':
                raise ValueError('Nested Git worktree is protected')
            directories.append(child.relative_to(path).as_posix())
        for name in names:
            if name == '.finished' and Path(current) == path:
                continue
            child = folder / name
            if is_link(child):
                raise ValueError('Link/reparse point: '+str(child))
            if name == '.git':
                raise ValueError('Nested Git worktree is protected')
            stat = child.stat()
            total += stat.st_size
            sha = digest(child)
            after = child.stat()
            if is_link(child) or (stat.st_ino, stat.st_size, stat.st_mtime_ns) != (after.st_ino, after.st_size, after.st_mtime_ns):
                raise ValueError('Task changed while sealing')
            files[child.relative_to(path).as_posix()] = dict(bytes=stat.st_size, mtimeNs=stat.st_mtime_ns, sha256=sha)
    return dict(files=files, directories=sorted(directories), bytes=total)


def keep_active(path, *, now=None):
    marker = Path(path) / '.keep'
    if not marker.exists():
        return False
    current = time.time() if now is None else now
    try:
        return (current - marker.stat().st_mtime) < POLICY['keepTtlDays'] * 86400
    except OSError:
        return True


def finish_task(build, path, *, release=False):
    """Mark completion once. An accepted release always uses the original seal."""
    path = run_path(build, Path(path).name)
    marker = path / '.finished'
    if marker.is_symlink() or (marker.exists() and (is_link(marker) or not marker.is_file())):
        raise ValueError('Invalid completion marker')
    with database(build) as db:
        records = rows(db)
    record = records.get(path.name)
    if release:
        if not record or record['status'] not in ('active', 'closed'):
            raise ValueError('Expected an active or sealed managed task')
        if keep_active(path) or path.name in protected_names(records, build=build) | activity.protected(build, records):
            raise ValueError('Protected task or active input')
        if record.get('blocked'):
            raise ValueError('Resolve the previous maintenance failure before release')
    if not record or record['status'] != 'closed':
        seal(build, path)
    if not marker.exists():
        marker.touch(exist_ok=False)
    if release:
        return maintain(build, accepted={path.name}, apply=True)


def seal(build, path):
    path = run_path(build, Path(path).name)
    if not path.is_dir():
        raise ValueError('Task directory is absent')
    with database(build) as db:
        records = rows(db)
        check_release_claims(records, [path.name])
        record = records.get(path.name)
    if not record:
        return False  # Historical task ownership remains with the existing policy.
    if record.get('processPid'):
        raise ValueError('Owned process is still running')
    if activity.coordination(build) and path.name in activity.runtime_names(build):
        raise ValueError('Cannot seal a queued or installed task')
    generation = record.get('generation',0)
    value = inventory(path)
    fingerprint = hashlib.sha256(json.dumps(value,sort_keys=True).encode()).hexdigest()
    manifest = metadata(build)/'sealed'/(path.name+'-'+fingerprint[:16]+'.json')
    write_json(manifest, value)
    evidence = compact_evidence(build,path,value)
    record.update(status='closed', closed=time.time(), reservedBytes=value['bytes'],
                  manifest=str(manifest), manifestSha256=digest(manifest), blocked=None, generation=generation+1,
                  evidence=str(evidence),evidenceSha256=digest(evidence))
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        other = rows(db)
        if (other[path.name].get('generation',0) != generation or other[path.name].get('processPid')
                or (activity.coordination(build) and path.name in activity.runtime_names(build))):
            raise ValueError('Task lifecycle changed while sealing')
        if not evidence.is_file() or digest(evidence)!=record['evidenceSha256']:
            raise ValueError('Evidence changed before its lifecycle commit')
        save(db, path.name, record)
    return True


def resume(build, name):
    path = run_path(build, name)
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        records = rows(db)
        check_release_claims(records, [name])
        record = records.get(name)
        if not record or record['status'] == 'released' or not path.is_dir():
            raise ValueError('Task is absent; use restore')
        if record['status'] in {'restoring','blocked-restore'}:
            raise ValueError('Incomplete restoration is protected; inspect its receipt')
        if record.get('processPid'):
            raise ValueError('Owned process is still running')
        record.update(status='active', blocked=None, generation=record.get('generation',0)+1)
        save(db, name, record)
    marker = path/'.finished'
    if marker.exists():
        real_path(marker).unlink()


def expected_inventory(record):
    path = real_path(record['manifest'])
    if digest(path) != record['manifestSha256']:
        raise ValueError('Sealed manifest changed')
    return json.loads(path.read_text(encoding='utf-8'))


def relative_member(name):
    path = PurePosixPath(name)
    if not name or '\\' in name or ':' in name or path.is_absolute() or '..' in path.parts or str(path) != name or '.git' in path.parts:
        raise ValueError('Unsafe archive member: '+name)
    return path


def verify_archive(archive, value, sha=None):
    archive = real_path(archive)
    actual_sha = digest(archive)
    if sha and actual_sha != sha:
        raise ValueError('Recovery archive digest changed')
    with zipfile.ZipFile(archive) as package:
        names = package.namelist()
        wanted = {'inventory.json', *('files/'+name for name in value['files'])}
        if len(names) != len(wanted) or set(names) != wanted:
            raise ValueError('Recovery member inventory differs')
        if json.loads(package.read('inventory.json')) != value:
            raise ValueError('Recovery manifest differs')
        for name, item in value['files'].items():
            relative_member(name)
            info = package.getinfo('files/'+name)
            if info.file_size != item['bytes']:
                raise ValueError('Recovery size differs')
            with package.open(info) as stream:
                h = hashlib.sha256()
                for block in iter(lambda: stream.read(1024*1024), b''):
                    h.update(block)
            if h.hexdigest() != item['sha256']:
                raise ValueError('Recovery payload differs')
    return actual_sha


def cold_usage(cold=None):
    cold = real_path(cold or POLICY['coldRoot'])
    root = cold
    if not root.exists():return 0
    total=0
    for item in root.iterdir():
        item=real_path(item)
        if item.is_file():total+=item.stat().st_size
        elif item.is_dir():
            for child in item.iterdir():
                child=real_path(child)
                if child.is_file():total+=child.stat().st_size
                elif child.is_dir():raise ValueError('Cold store contains an unindexed nested directory')
    return total


def compact_evidence(build,path,value):
    """Keep bounded source/receipts/log excerpts, rather than a second full run."""
    contents={'.artifact-inventory.json':json.dumps(value,ensure_ascii=False).encode('utf-8')}
    source_extensions={'.py','.cpp','.hpp','.h','.c','.patch','.diff','.glsl','.comp','.frag','.vert','.hlsl',
                       '.inc','.inl','.hlsli','.slang','.wgsl','.metal','.cu','.cuh','.cs','.js','.ts','.tsx','.jsx',
                       '.lua','.ps1','.bat','.cmd','.sh','.cmake','.toml','.yaml','.yml','.azureproject','.azscene','.azmaterial'}
    sources = {}
    candidates=[]
    for name,item in value['files'].items():
        suffix=Path(name).suffix.lower()
        priority=0 if suffix in source_extensions else 1 if suffix in {'.json','.csv','.txt','.md','.xml'} else 2 if suffix=='.log' else 3 if suffix=='.png' else 9
        if priority<9:candidates.append((priority,name,item))
    images=sorted(n for p,n,i in candidates if p==3)
    image_selection={images[0],images[len(images)//2],images[-1]} if images else set()
    total=len(contents['.artifact-inventory.json'])
    for priority,name,item in sorted(candidates):
        if name=='.artifact-inventory.json':raise ValueError('Reserved evidence member name')
        file=path/name
        if priority == 0:
            sources[name] = real_path(file)
            total += item['bytes']
            continue
        if priority==2:
            with file.open('rb') as stream:
                data=stream.read(32768)
                if item['bytes']>65536:
                    stream.seek(-32768,2);data+=b'\n--- retained log head/tail ---\n'+stream.read(32768)
                else:data+=stream.read()
        else:
            limit=2*2**20
            if priority==3 and name not in image_selection:continue
            if item['bytes']>limit:
                continue
            data=file.read_bytes()
            if hashlib.sha256(data).hexdigest()!=item['sha256']:raise ValueError('Evidence source changed after inventory')
        stat=file.stat()
        if (stat.st_size,stat.st_mtime_ns)!=(item['bytes'],item['mtimeNs']):raise ValueError('Evidence input changed while reading')
        if total+len(data)>POLICY['evidenceBytes']:
            continue
        contents[name]=data;total+=len(data)
    fingerprint=hashlib.sha256(json.dumps(value,sort_keys=True).encode()).hexdigest()
    folder=real_path(metadata(build)/'evidence');folder.mkdir(parents=True,exist_ok=True)
    target=real_path(folder/(path.name+'-'+fingerprint[:16]+'.zip'))
    def verify():
        with zipfile.ZipFile(target) as package:
            if set(package.namelist())!={'files/'+n for n in contents.keys() | sources.keys()}:raise ValueError('Evidence member mismatch')
            for name in sources:
                with package.open('files/'+name) as member:
                    if hashlib.file_digest(member, 'sha256').hexdigest() != value['files'][name]['sha256']:
                        raise ValueError('Evidence source digest differs')
            for name,data in contents.items():
                if package.read('files/'+name)!=data:raise ValueError('Evidence payload mismatch')
    if target.exists():
        verify()
        return target
    with zipfile.ZipFile(target,'x',zipfile.ZIP_DEFLATED,compresslevel=3) as package:
        for name,data in contents.items():relative_member(name);package.writestr('files/'+name,data)
        for name, source in sources.items():
            relative_member(name)
            package.write(source, 'files/'+name)
    verify()
    return target


def pack(build, name, record, *, cold=None, deadline=float('inf')):
    path = run_path(build, name)
    value = expected_inventory(record)
    if inventory(path) != value:
        raise ValueError('Task differs from sealed content; resume and close again')
    cold = real_path(cold or POLICY['coldRoot'])
    cold.mkdir(parents=True, exist_ok=True)
    archive = cold/(name+'-'+record['manifestSha256'][:12]+'.zip')
    if not archive.exists():
        estimate = value['bytes'] + len(json.dumps(value).encode()) + 65536
        if estimate > shutil.disk_usage(cold).free:
            raise ValueError('Insufficient space for recovery archive')
        temporary = real_path(archive.with_suffix('.partial'))
        if temporary.exists():
            raise ValueError('Incomplete recovery package needs inspection')
        with zipfile.ZipFile(temporary, 'x', zipfile.ZIP_DEFLATED, compresslevel=3) as package:
            package.writestr('inventory.json', json.dumps(value))
            for member in value['files']:
                if time.monotonic() > deadline:
                    raise TimeoutError('Maintenance time budget reached; partial archive retained')
                package.write(path/member, 'files/'+member)
        verify_archive(temporary, value)
        os.replace(temporary, archive)
    sha = verify_archive(archive, value, record.get('archiveSha256'))
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        latest = rows(db)[name]
        if latest['status'] != 'closed' or lifecycle(latest) != lifecycle(record):
            raise ValueError('Task lifecycle changed while archiving')
        latest.update(archive=str(archive), archiveSha256=sha)
        save(db, name, latest)
        record.update(archive=str(archive), archiveSha256=sha)
    return value


def lifecycle(record):
    return (record.get('generation',0),record['status'],record.get('closed'),record.get('manifestSha256'))


def protected_names(records, *, build=None, now=None):
    current = time.time() if now is None else now
    runs_dir = (Path(build) / 'runs') if build is not None else None
    roots = []
    for consumer, r in records.items():
        if r.get('status') != 'active':
            continue
        inputs = r.get('inputs', [])
        if not inputs:
            continue
        ext = r.get('externalConsumer')
        if ext:
            try:
                if not Path(ext).is_dir():
                    continue
            except OSError:
                continue
        elif runs_dir is not None and not r.get('processPid'):
            cpath = runs_dir / consumer
            if cpath.is_dir():
                try:
                    latest = max(r.get('created', 0), cpath.stat().st_mtime)
                except OSError:
                    latest = r.get('created', 0)
                if (current - latest) >= POLICY['staleActiveDays'] * 86400:
                    continue
        roots.extend(inputs)
    return activity.input_chain(records, roots)


def reconcile_index(build, *, apply=False, now=None):
    """Purge dead external-input leases and ghost active rows whose directories disappeared."""
    build = real_path(build)
    current = time.time() if now is None else now
    runs_dir = build / 'runs'
    with database(build) as db:
        records = rows(db)
    dead_external = []
    ghost_active = []
    for name, record in records.items():
        if record.get('status') != 'active':
            continue
        ext = record.get('externalConsumer')
        if ext:
            try:
                alive = Path(ext).is_dir()
            except OSError:
                alive = False
            if not alive:
                dead_external.append(name)
        elif not record.get('processPid'):
            if not (runs_dir / name).is_dir():
                ghost_active.append(name)
    if apply and (dead_external or ghost_active):
        reconciled_ext = []
        reconciled_ghost = []
        with database(build, True) as db:
            db.execute('BEGIN IMMEDIATE')
            latest = rows(db)
            for name in dead_external:
                rec = latest.get(name)
                if rec and rec.get('status') == 'active' and rec.get('externalConsumer'):
                    try:
                        alive = Path(rec['externalConsumer']).is_dir()
                    except OSError:
                        alive = False
                    if not alive:
                        db.execute('DELETE FROM runs WHERE name=?', (name,))
                        reconciled_ext.append(name)
            for name in ghost_active:
                rec = latest.get(name)
                if (rec and rec.get('status') == 'active' and not rec.get('externalConsumer')
                        and not rec.get('processPid') and not (runs_dir / name).is_dir()):
                    rec.update(status='released', reservedBytes=0, released=current,
                               blocked=None, reconciledMissing=True)
                    save(db, name, rec)
                    reconciled_ghost.append(name)
        dead_external = reconciled_ext
        ghost_active = reconciled_ghost
    return dict(applied=apply, deadExternalLeases=sorted(dead_external),
                ghostActiveRuns=sorted(ghost_active))


CAPTURE_REVIEW = 'Native capture requires explicit archival review'


def verification_blocked(record, reviewed=False):
    reason = record.get('blocked')
    if reviewed and reason == CAPTURE_REVIEW:
        return False
    return bool(reason) and reason != 'Git state changed during maintenance'


def verify_capture_copies(build, path, files, sources):
    """Only accept isolated copies of an exact, committed source-tree file."""
    captures = {k for k in files if Path(k).suffix.lower() in {'.rdc', '.nsight-gfx', '.rpd'}}
    if set(sources) != captures:
        raise ValueError(CAPTURE_REVIEW)
    if not captures:
        return {}
    engine = build.parent
    git = ['git', '--no-optional-locks', '-C', str(engine)]
    proof = {}
    for key in sorted(captures):
        relative = Path(sources[key])
        if (relative.anchor or '..' in relative.parts or ':' in str(relative)
                or len(relative.parts) >= len(Path(key).parts)
                or Path(key).parts[-len(relative.parts):] != relative.parts):
            raise ValueError(CAPTURE_REVIEW)
        source = real_path(engine / relative)
        copy = real_path(path / key)
        if (not source.is_relative_to(engine) or source.is_relative_to(build)
                or not copy.is_relative_to(path) or not source.is_file()
                or copy.stat().st_nlink != 1 or source.samefile(copy)
                or digest(source) != files[key]['sha256']):
            raise ValueError(CAPTURE_REVIEW)
        try:
            # Use a literal Git path and raw bytes, including for filtered checkouts.
            entry = subprocess.check_output(git + ['--literal-pathspecs', 'ls-tree', '-z', 'HEAD',
                                                    '--', relative.as_posix()], stderr=subprocess.PIPE)
            blob = subprocess.check_output(git + ['hash-object', '--no-filters', '--', str(source)],
                                           stderr=subprocess.PIPE).strip()
        except subprocess.CalledProcessError as error:
            raise ValueError(CAPTURE_REVIEW) from error
        if entry.split(b'\t', 1)[0] not in (b'100644 blob '+blob, b'100755 blob '+blob):
            raise ValueError(CAPTURE_REVIEW)
        proof[key] = dict(source=relative.as_posix(), sha256=files[key]['sha256'], blob=blob.decode('ascii'))
    return proof


def task_protected(build, path, records):
    runs = Path(build).absolute() / 'runs'
    path = Path(path).absolute()
    if runs not in path.parents:
        return False
    name = path.relative_to(runs).parts[0]
    return (records.get(name, {}).get('status') in ('active', 'releasing', 'blocked-release')
            or name in protected_names(records, build=build)
            or name in activity.protected(build, records))


def input_protected(build, path):
    with database(build) as db:
        return task_protected(build, path, rows(db))


@contextmanager
def removal_guard(build, path):
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        yield not task_protected(build, path, rows(db))


def orphan_evidence(build,records,now):
    folder=real_path(metadata(build)/'evidence')
    if not folder.exists():return []
    referenced={r.get('evidence') for r in records.values()}
    found=[]
    for path in folder.glob('*.zip'):
        path=real_path(path)
        if str(path) in referenced or now-path.stat().st_mtime<POLICY['evidenceDays']*86400:continue
        name,separator,fingerprint=path.stem.rpartition('-')
        if separator and name in records and len(fingerprint)==16:found.append(path)
    return found


def volume_status(build):
    from .artifact_pressure import LOW, HIGH, WRITE_RESERVE
    free = shutil.disk_usage(build)[2]
    floor = WRITE_RESERVE if activity.coordination(build) else 0
    return dict(volumeFreeBytes=free, volumeReserveBytes=floor, volumeTargetBytes=HIGH,
                volumeBytesToReserve=max(0, floor-free), volumeBytesToTarget=max(0, HIGH+1-free),
                pressureTriggerBelowBytes=LOW, pressureReleaseAboveBytes=HIGH)


def status(build):
    start = time.monotonic()
    with database(build) as db:
        records = rows(db)
    root = real_path(real_path(build)/'runs')
    children = list(root.iterdir()) if root.exists() else []
    keep_markers = 0
    historical = 0
    for path in children:
        try:
            linked = is_link(path)
        except FileNotFoundError:
            # A concurrent maintenance batch may remove this enumerated child.
            try:
                path.lstat()
            except FileNotFoundError:
                continue
            raise
        if path.is_dir():
            if path.name not in records:
                historical += 1
            if not linked and (path/'.keep').is_file():
                keep_markers += 1
    now = time.time()
    pinned = activity.pinned_names(build, now=now)
    stale_active = 0
    for name, record in records.items():
        if record.get('status') == 'active' and not record.get('externalConsumer') and not record.get('processPid'):
            rpath = root / name
            if rpath.is_dir():
                try:
                    latest = max(record.get('created', 0), rpath.stat().st_mtime)
                except OSError:
                    latest = record.get('created', 0)
                if (now - latest) >= POLICY['staleActiveDays'] * 86400:
                    stale_active += 1
    return dict(managedTasks=len(records), residentReservationBytes=reservation(records), poolLimitBytes=None,
                historicalTasks=historical,
                rootKeepMarkers=keep_markers,
                staleActiveTasks=stale_active,
                pinnedTasks=sorted(pinned),
                activeInputTasks=sorted(protected_names(records, build=build, now=now)),
                coldStoreBytes=cold_usage(),coldStoreLimitBytes=None,
                blocked={n:r['blocked'] for n,r in records.items() if r.get('blocked')},
                recursiveScan=False, seconds=time.monotonic()-start, **volume_status(build))


def pending_dispatchers(queue):
    path = queue / 'dispatch.sqlite3'
    if not path.is_file():
        return set()
    from contextlib import closing
    try:
        with closing(sqlite3.connect(path.as_uri()+'?mode=ro', uri=True)) as db:
            return {row[0] for row in db.execute("SELECT pid FROM jobs WHERE state='pending'")}
    except sqlite3.Error:
        return set()


def active_processes(engine):
    if os.name != 'nt':
        return ['Process audit is unavailable on this platform']
    script = "$OutputEncoding=[Console]::OutputEncoding=[System.Text.UTF8Encoding]::new($false); Get-CimInstance Win32_Process | Where-Object { $_.Name -match '^(cl|link|ninja|ctest|msbuild|qrenderdoc|renderdoccmd|python|cmake|Azure.*)\\.exe$' } | Select-Object ProcessId,Name,ExecutablePath,CommandLine | ConvertTo-Json -Compress"
    result = subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', script], capture_output=True, text=True,encoding='utf-8', timeout=10,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    if result.returncode:
        raise ValueError('Could not audit active processes')
    if not result.stdout or not result.stdout.strip():raise ValueError('Process audit returned no inventory')
    data = json.loads(result.stdout)
    data=data if isinstance(data,list) else [data]
    if not any(item.get('ProcessId')==os.getpid() for item in data):raise ValueError('Process audit is incomplete')
    with database(Path(engine)/'build') as db:
        identifiers = {key.lower() for key, r in rows(db).items() if r['status'] != 'released'}
    engine = str(Path(engine)).lower().replace('/', '\\')
    from .shared_resources import DEFAULT_QUEUE
    waiting = pending_dispatchers(DEFAULT_QUEUE)
    script_path = str(DEFAULT_QUEUE.parent/'tools/dispatch.py').lower()
    launcher = re.compile(r'^\s*(?:"[^"]+"|\S+)(?:\s+-(?:b|u|x\s+utf8))*\s+"?'
                          + re.escape(script_path) + r'"?\s+run(?:\s|$)')
    busy = []
    for item in data:
        if item['ProcessId'] in (os.getpid(), os.getppid()):
            continue
        name = item['Name'].lower()
        command = ((item.get('ExecutablePath') or '')+' '+(item.get('CommandLine') or '')).lower().replace('/', '\\')
        arguments = (item.get('CommandLine') or '').lower().replace('/', '\\')
        if name == 'python.exe' and item['ProcessId'] in waiting and launcher.match(arguments):
            continue
        compiler = name in {'cl.exe','link.exe','ninja.exe','ctest.exe','msbuild.exe','qrenderdoc.exe','renderdoccmd.exe'}
        local = engine in command and (name.startswith('azure') or name in {'python.exe','cmake.exe'})
        targets = activity.command_runs(command, identifiers)
        if targets or (local and arguments and engine in arguments) or (compiler and engine in command):
            busy.append(dict(pid=item['ProcessId'], name=name, runs=targets))
    return busy


def tracked_paths(engine):
    repo = Path(subprocess.check_output(['git','-C',str(engine),'rev-parse','--show-toplevel'], text=True).strip()).resolve()
    protected=set();roots=[]
    for entry in subprocess.check_output(['git','-C',str(repo),'ls-files','--stage','-z']).split(b'\0'):
        if not entry:continue
        metadata,name=entry.split(b'\t',1);relative=Path(os.fsdecode(name))
        if relative.is_absolute() or '..' in relative.parts:raise ValueError('Git index path is outside its worktree')
        path=repo/relative;protected.add(path)
        # Indexed links protect both the link name and its referent. Ordinary
        # entries need no per-file filesystem walk; deletion validates its own path.
        mode=metadata.split(b' ',1)[0]
        if mode==b'120000':
            referent=path.resolve();protected.add(referent);roots.append(referent)
        elif mode==b'160000':roots.append(path)
    return TrackedPaths(protected,roots)


def git_state(engine):
    # Unrelated edits in a working tree do not change the tracked path guard.
    data = subprocess.check_output(['git', '--no-optional-locks', '-C', str(engine),
                                    'ls-files', '--stage', '--full-name', '-z', '--', ':/'],
                                   stderr=subprocess.DEVNULL)
    return hashlib.sha256(data).hexdigest()


@contextmanager
def maintenance_lock(build):
    path = real_path(metadata(build)/'artifact-maintenance.lock')
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a+b') as stream:
        if path.stat().st_size == 0:
            stream.write(b'0');stream.flush()
        stream.seek(0)
        if os.name == 'nt':
            import msvcrt
            msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(stream, fcntl.LOCK_EX|fcntl.LOCK_NB)
        yield


class MaintenanceGitChanged(Exception):
    pass


def save_batch_receipt(db, report, item=None):
    receipt = {key: report[key] for key in ('batchId', 'status', 'items', 'stopReason')}
    if item is not None:
        receipt['items'] = [*receipt['items'], item]
    db.execute('INSERT OR REPLACE INTO maintenance_receipts VALUES (?, ?, ?)',
               (report['batchId'], time.time(), json.dumps(receipt)))


def maintain(build, *, accepted=None, apply=False, cold=None, now=None, busy=None, tracked=None, git=None,
             deadline=None, capture_copies=None, skip_runs=()):
    capture_copies = capture_copies or {}
    if capture_copies and (accepted is None or not set(capture_copies).issubset(accepted)):
        raise ValueError(CAPTURE_REVIEW)
    now = time.time() if now is None else now
    build = real_path(build)
    if apply and accepted is None:
        reconcile_index(build, apply=True, now=now)
    with database(build) as db:
        records = rows(db)
    candidates = []
    direct_reclaim = {}
    references = protected_names(records, build=build, now=now) | activity.protected(build, records, now=now)
    for name, record in records.items():
        if name in skip_runs:
            continue
        if accepted is not None and name not in accepted:
            continue
        if record.get('externalConsumer') or name in references:
            continue
        path = run_path(build, name)
        marker = path/'.finished'
        if keep_active(path, now=now):
            continue
        if record['status'] == 'closed':
            if (accepted is None and not record.get('retainRecovery')
                    and (path / '.keep').exists() and not keep_active(path, now=now)
                    and path.is_dir()):
                try:
                    mtime = path.stat().st_mtime
                except OSError:
                    continue
                if now - max(record.get('closed', 0), mtime) >= record.get('retentionDays', POLICY['retentionDays']) * 86400:
                    candidates.append(name)
                    direct_reclaim[name] = 'expired-keep'
            elif not verification_blocked(record, name in capture_copies) and marker.is_file():
                if accepted is not None or now-max(record['closed'], marker.stat().st_mtime) >= record.get('retentionDays',POLICY['retentionDays'])*86400:
                    candidates.append(name)
            elif (accepted is None and not record.get('retainRecovery')
                  and record.get('blocked') in DRIFT_ERRORS and path.is_dir()):
                try:
                    mtime = path.stat().st_mtime
                except OSError:
                    continue
                if now - max(record.get('closed', 0), mtime) >= record.get('retentionDays', POLICY['retentionDays']) * 86400:
                    candidates.append(name)
                    direct_reclaim[name] = 'expired-drift-blocked'
        elif (accepted is None and record['status'] == 'active'
              and not record.get('retainRecovery') and not record.get('processPid') and path.is_dir()):
            try:
                mtime = path.stat().st_mtime
            except OSError:
                continue
            if now - max(record.get('created', 0), mtime) >= POLICY['staleActiveDays'] * 86400:
                candidates.append(name)
                direct_reclaim[name] = 'stale-active'
    candidates.sort(key=lambda name: records[name]['reservedBytes'], reverse=True)
    expired = [n for n,r in records.items() if r['status']=='released' and r.get('archive')
               and r.get('recoveryDays',POLICY['recoveryDays']) is not None
               and now-r['released'] >= r.get('recoveryDays',POLICY['recoveryDays'])*86400
               and n not in references and not r.get('blocked')]
    expired_evidence=[n for n,r in records.items() if r['status']=='released' and r.get('evidence')
                      and now-r['released']>=POLICY['evidenceDays']*86400 and n not in references and not r.get('blocked')]
    orphans = [] if accepted is not None else orphan_evidence(build, records, now)
    if accepted is not None:
        expired, expired_evidence, orphans = [], [], []
    report = dict(applied=apply, candidates=[str(run_path(build,n)) for n in candidates],
                  expiredRecoveryTasks=expired,expiredEvidenceTasks=expired_evidence,expiredUnreferencedEvidence=[str(p) for p in orphans],items=[],status='preview')
    if not apply or not (candidates or expired or expired_evidence or orphans):
        if apply:report['status']='idle'
        return report
    busy = active_processes(build.parent) if busy is None else busy
    blocked = [key for key in candidates if activity.occupied(busy, key)]
    if blocked:
        report['occupiedRuns'] = blocked
        candidates = [key for key in candidates if key not in blocked]
    if activity.occupied(busy) or (blocked and not candidates and not (expired or expired_evidence or orphans)):
        report.update(status='deferred-active-work', activeProcesses=[
            row for row in busy if activity.occupied([row]) or any(activity.occupied([row], k) for k in blocked)])
        return report
    # An explicit release has a bounded set of roots and never expires archives.
    # Revalidate all of those roots when a concurrent commit changes the index.
    recheck_targets = accepted is not None and git is None and tracked is None
    git = (lambda: git_state(build.parent)) if git is None else git
    before = git()
    tracked = tracked_paths(build.parent) if tracked is None else tracked

    def check_git():
        nonlocal before
        current_index = git()
        if current_index == before:
            return
        if not recheck_targets:
            raise MaintenanceGitChanged
        refreshed = tracked_paths(build.parent)
        if any(refreshed.protects(build/'runs'/name) for name in candidates) or git() != current_index:
            raise MaintenanceGitChanged
        report.setdefault('indexRechecks', []).append(dict(previous=before, current=current_index))
        before = current_index

    deadline = float('inf') if deadline is None else deadline
    batch_size = POLICY['maximumBatch']
    with maintenance_lock(build):
        with database(build) as db:
            current = rows(db)
        report.update(batchId=uuid.uuid4().hex, status='running', stopReason=None)
        with database(build, True) as db:
            db.execute('CREATE TABLE IF NOT EXISTS maintenance_receipts '
                       '(id TEXT PRIMARY KEY, updated REAL NOT NULL, data TEXT NOT NULL)')
            db.execute('DELETE FROM maintenance_receipts WHERE updated < ?',
                       (time.time()-POLICY['evidenceDays']*86400,))
            save_batch_receipt(db, report)
        try:
            apply_managed_batch(build, current, candidates, expired, expired_evidence, orphans,
                                report, cold, now, tracked, check_git, deadline, batch_size, accepted=accepted,
                                capture_copies=capture_copies, direct_reclaim=direct_reclaim)
            check_git()
            report['status'] = 'blocked' if any('blocked' in item for item in report['items']) else 'completed'
        except MaintenanceGitChanged:
            report.update(status='deferred-git-state-changed', stopReason='git-state-changed')
        except (OSError, ValueError, KeyError, sqlite3.Error, zipfile.BadZipFile) as error:
            report.update(status='interrupted', stopReason=str(error))
            raise
        finally:
            with database(build, True) as db:
                save_batch_receipt(db, report)
            write_json(metadata(build)/'managed-maintenance-latest.json', report)
    return report


def apply_managed_batch(build, current, candidates, expired, expired_evidence, orphans,
                        report, cold, now, tracked, check_git, deadline, batch_size, accepted=None,
                        capture_copies=None, direct_reclaim=None):
    direct_reclaim = direct_reclaim or {}
    items = report['items']
    for name in expired[:batch_size]:
        if time.monotonic() >= deadline:
            break
        record = current[name]
        archive = real_path(record['archive'])
        owned = real_path(cold or POLICY['coldRoot'])
        expected_name = name+'-'+record['manifestSha256'][:12]+'.zip'
        if archive.parent != owned or archive.name != expected_name or digest(archive) != record['archiveSha256']:
            raise ValueError('Expired recovery package ownership/digest differs')
        item = dict(expiredRecoveryTask=name, recoveryDays=record.get('recoveryDays',POLICY['recoveryDays']))
        with database(build, True) as db:
            db.execute('BEGIN IMMEDIATE')
            refreshed = rows(db);latest = refreshed[name]
            if (name in protected_names(refreshed, build=build, now=now) | activity.protected(build, refreshed, now=now) or latest['status'] != 'released'
                or lifecycle(latest) != lifecycle(record) or latest.get('archive') != str(archive)
                or latest.get('released') != record['released'] or run_path(build,name).exists()):
                continue
            check_git()
            archive.unlink()
            latest.update(archive=None, archiveExpiredAt=now, expiredArchiveSha256=record['archiveSha256'])
            save(db,name,latest)
            save_batch_receipt(db, report, item)
        items.append(item)
    for name in expired_evidence[:max(0,batch_size-len(items))]:
        if time.monotonic() >= deadline:
            break
        record=current[name];evidence=real_path(record['evidence'])
        if evidence.parent!=metadata(build)/'evidence' or not evidence.name.startswith(name+'-') or digest(evidence)!=record['evidenceSha256']:
            raise ValueError('Expired compact evidence ownership/digest differs')
        item = dict(expiredEvidenceTask=name,evidenceDays=POLICY['evidenceDays'])
        with database(build,True) as db:
            db.execute('BEGIN IMMEDIATE');refreshed=rows(db);latest=refreshed[name]
            if (latest['status']!='released' or lifecycle(latest)!=lifecycle(record)
                or name in protected_names(refreshed, build=build, now=now) | activity.protected(build, refreshed, now=now) or latest.get('evidence')!=str(evidence) or run_path(build,name).exists()):
                continue
            check_git()
            evidence.unlink();latest.update(evidence=None,evidenceExpiredAt=now);save(db,name,latest)
            save_batch_receipt(db, report, item)
        items.append(item)
    for evidence in orphans[:max(0,batch_size-len(items))]:
        if time.monotonic() >= deadline:
            break
        with zipfile.ZipFile(evidence) as package:
            entry=package.getinfo('files/.artifact-inventory.json')
            original=json.loads(package.read(entry))
            expected=hashlib.sha256(json.dumps(original,sort_keys=True).encode()).hexdigest()[:16]
            if evidence.stem.rsplit('-',1)[-1]!=expected or package.testzip():
                raise ValueError('Unreferenced evidence ownership differs')
        item = dict(expiredUnreferencedEvidence=str(evidence))
        with database(build,True) as db:
            db.execute('BEGIN IMMEDIATE')
            if str(evidence) in {r.get('evidence') for r in rows(db).values()}:
                continue
            if now-evidence.stat().st_mtime<POLICY['evidenceDays']*86400:
                continue
            check_git()
            evidence.unlink()
            save_batch_receipt(db, report, item)
        items.append(item)
    references = protected_names(current, build=build, now=now) | activity.protected(build, current, now=now)
    for name in candidates[:max(0,batch_size-len(items))]:
        if time.monotonic() >= deadline:
            break
        path = run_path(build, name)
        record = current[name]
        reason = direct_reclaim.get(name)
        if name in references or keep_active(path, now=now):
            continue
        if reason is None and record['status'] != 'closed':
            continue
        try:
            if (tracked.protects(path) if isinstance(tracked, TrackedPaths)
                    else any(p == path or path in p.parents for p in tracked)):
                raise ValueError('Tracked content is protected')
            if reason is not None:
                logical_bytes, newest = inspect_tree(path)
                if reason == 'stale-active' and now - newest < POLICY['staleActiveDays'] * 86400:
                    continue
                if activity.coordination(build) and activity.occupied(active_processes(build.parent), name):
                    report.setdefault('occupiedRuns', []).append(name)
                    continue
                with database(build, True) as db:
                    db.execute('BEGIN IMMEDIATE')
                    latest = rows(db)
                    cur_rec = latest.get(name)
                    if (not cur_rec or name in protected_names(latest, build=build, now=now)
                            or name in activity.protected(build, latest, now=now)
                            or lifecycle(cur_rec) != lifecycle(record)
                            or cur_rec.get('processPid')
                            or keep_active(path, now=now)):
                        continue
                    if reason == 'stale-active' and (cur_rec['status'] != 'active' or cur_rec.get('retainRecovery')):
                        continue
                    if reason in ('expired-drift-blocked', 'expired-keep') and (cur_rec['status'] != 'closed' or cur_rec.get('retainRecovery')):
                        continue
                    if time.monotonic() >= deadline:
                        break
                    check_git()
                    claim = dict(cur_rec, status='releasing', generation=cur_rec.get('generation', 0)+1,
                                 releaseBatch=report['batchId'], blocked='Release pending verification')
                    save(db, name, claim)
                free_before = shutil.disk_usage(build).free
                remove_artifact(build, path, tracked, apply=True)
                item = dict(path=str(path), archive=record.get('archive'),
                            archiveSha256=record.get('archiveSha256'), evidence=record.get('evidence'),
                            logicalBytes=logical_bytes, volumeFreedBytes=None, releaseReason=reason)
                try:
                    item['volumeFreedBytes'] = shutil.disk_usage(build).free-free_before
                except OSError as error:
                    item['volumeMeasurementError'] = str(error)
                with database(build, True) as db:
                    db.execute('BEGIN IMMEDIATE')
                    if rows(db)[name] != claim or path.exists():
                        raise ValueError('Task changed during removal')
                    released = claim.copy()
                    released.update(status='released', reservedBytes=0, released=time.time(),
                                    blocked=None, releaseReason=reason)
                    save(db, name, released)
                    save_batch_receipt(db, report, item)
                items.append(item)
                continue
            value=expected_inventory(record)
            explicit_copies = (capture_copies or {}).get(name)
            copies = verify_capture_copies(build, path, value['files'], explicit_copies) if explicit_copies is not None else {}
            evidence=real_path(record['evidence'])
            if evidence.parent!=metadata(build)/'evidence' or digest(evidence)!=record['evidenceSha256']:
                raise ValueError('Compact evidence ownership/digest differs')
            if record.get('retainRecovery'):
                value = pack(build, name, record, cold=cold, deadline=deadline)
            if inventory(path) != value or keep_active(path, now=now):
                raise ValueError('Task changed after recovery verification')
            if activity.coordination(build) and activity.occupied(active_processes(build.parent), name):
                report.setdefault('occupiedRuns', []).append(name)
                continue
            # Claim only this sealed generation. Filesystem deletion can take
            # minutes and must not hold the shared task index write lock.
            with database(build, True) as db:
                db.execute('BEGIN IMMEDIATE')
                latest = rows(db)
                marker = path/'.finished'
                if (name in protected_names(latest, build=build, now=now) or name in activity.protected(build, latest, now=now) or latest[name]['status'] != 'closed'
                    or verification_blocked(latest[name], bool(copies))
                    or lifecycle(latest[name]) != lifecycle(record) or keep_active(path, now=now)
                    or not marker.is_file() or (accepted is None and now-marker.stat().st_mtime < record.get('retentionDays',POLICY['retentionDays'])*86400)):
                    continue
                if time.monotonic() >= deadline:
                    break
                check_git()
                claim = dict(record, status='releasing', generation=record.get('generation', 0)+1,
                             releaseBatch=report['batchId'], blocked='Release pending verification')
                save(db, name, claim)
            free_before = shutil.disk_usage(build).free
            remove_artifact(build, path, tracked, apply=True)
            item = dict(path=str(path), archive=record.get('archive'),
                        archiveSha256=record.get('archiveSha256'), evidence=record['evidence'],
                        logicalBytes=value['bytes'], volumeFreedBytes=None)
            if copies:
                item['reviewedCopies'] = copies
            try:
                item['volumeFreedBytes'] = shutil.disk_usage(build).free-free_before
            except OSError as error:
                item['volumeMeasurementError'] = str(error)
            with database(build, True) as db:
                db.execute('BEGIN IMMEDIATE')
                if rows(db)[name] != claim or path.exists():
                    raise ValueError('Task changed during removal')
                record = claim.copy()
                record.update(status='released', reservedBytes=0, released=time.time(), blocked=None)
                save(db, name, record)
                save_batch_receipt(db, report, item)
        except (OSError, ValueError, TimeoutError, zipfile.BadZipFile) as error:
            item = dict(path=str(path), blocked=str(error))
            with database(build, True) as db:
                db.execute('BEGIN IMMEDIATE')
                latest = rows(db)[name]
                if latest['status']=='closed' and lifecycle(latest)==lifecycle(record):
                    latest['blocked'] = str(error)
                    save(db, name, latest)
                elif latest['status']=='releasing' and latest.get('releaseBatch')==report['batchId']:
                    latest.update(status='blocked-release', blocked=str(error))
                    save(db, name, latest)
                save_batch_receipt(db, report, item)
        items.append(item)


def restore(build, name):
    path = run_path(build, name)
    with database(build, True) as db:
        db.execute('BEGIN IMMEDIATE')
        records = rows(db);record = records.get(name)
        check_release_claims(records, [name])
        if not record or record['status'] != 'released' or path.exists():
            raise ValueError('Restore requires an absent, released managed task')
        if not record.get('archive'):
            raise ValueError('Rebuild generated outputs using retained evidence; no full recovery package is registered')
        value = expected_inventory(record)
        verify_archive(record['archive'], value, record['archiveSha256'])
        from .artifact_budget import evaluate
        usage = shutil.disk_usage(build)
        if not evaluate(total=usage.total, free=usage.free, used=0, planned=value['bytes'])['allowed']:
            raise ValueError('Restore exceeds the filesystem reserve')
        path.mkdir()
        record.update(status='restoring', reservedBytes=value['bytes'], generation=record.get('generation',0)+1)
        save(db,name,record)
    try:
        with zipfile.ZipFile(record['archive']) as package:
            for directory in value['directories']:
                real_path(path/str(relative_member(directory))).mkdir(parents=True, exist_ok=True)
            for member, item in value['files'].items():
                target = real_path(path/str(relative_member(member)))
                target.parent.mkdir(parents=True, exist_ok=True)
                with package.open('files/'+member) as source, target.open('xb') as output:
                    shutil.copyfileobj(source, output, 1024*1024)
                os.utime(target, ns=(item['mtimeNs'], item['mtimeNs']))
        if inventory(path) != value:
            raise ValueError('Restored bytes differ; preserve the directory for inspection')
        record.update(status='active', reservedBytes=value['bytes'], blocked=None)
    except Exception as error:
        record.update(status='blocked-restore', blocked=str(error))
        with database(build,True) as db:
            save(db,name,record)
        raise
    with database(build,True) as db:
        save(db, name, record)
    return dict(status='restored', path=str(path), missingInputs=[n for n in record.get('inputs',[]) if not run_path(build,n).exists()])


def measure(path):
    root = real_path(path)
    if not root.is_dir():
        raise FileNotFoundError('Task directory is missing: ' + str(root))
    identity = root.stat()
    for attempt in range(3):
        try:
            return _measure_tree(root, identity)
        except PermissionError as error:
            if getattr(error, 'winerror', None) != 5 or attempt == 2:
                raise
            # Windows can deny enumeration briefly while a child directory is deleted.
            time.sleep(0.05)


def _measure_tree(root, identity):
    total = 0
    pending=[root];directories=[]
    def inspect(info,name):
        if stat.S_ISLNK(info.st_mode) or getattr(info,'st_file_attributes',0)&1024:
            raise ValueError('Link/reparse point: '+str(name))
    while pending:
        directory=pending.pop()
        try:
            inspect(os.stat(directory,follow_symlinks=False),directory)
            directories.append(directory)
            with os.scandir(directory) as entries:
                for entry in entries:
                    # Fresh metadata also handles linker files removed after
                    # enumeration; Windows DirEntry metadata may be cached.
                    try:info=os.stat(entry.path,follow_symlinks=False)
                    except FileNotFoundError:continue
                    inspect(info,entry.path)
                    if stat.S_ISDIR(info.st_mode):
                        if entry.name=='.git':raise ValueError('Nested Git worktree is protected')
                        pending.append(entry.path)
                    else:
                        total += info.st_size
        except FileNotFoundError:continue
    # Recheck visited directory names before accepting the count. A parent
    # replaced by a junction during enumeration must invalidate the sample.
    for directory in directories:
        try:inspect(os.stat(directory,follow_symlinks=False),directory)
        except FileNotFoundError:continue
    current=real_path(root).stat()
    if (current.st_dev,current.st_ino)!=(identity.st_dev,identity.st_ino):raise ValueError('Task directory identity changed')
    return total


def managed_environment(temporary, base=None):
    """Keep foreground scratch and SDK caches inside the charged task tree."""
    temporary=real_path(Path(temporary));temporary.mkdir(parents=True,exist_ok=True)
    environment=dict(os.environ if base is None else base)
    environment.update({key:str(temporary) for key in ('TEMP','TMP','TMPDIR','SQLITE_TMPDIR')})
    for key,name in {'DOTNET_CLI_HOME':'dotnet-home','NUGET_PACKAGES':'nuget-packages',
                     'NUGET_HTTP_CACHE_PATH':'nuget-http','NUGET_PLUGINS_CACHE_PATH':'nuget-plugins',
                     'NUGET_SCRATCH':'nuget-scratch','DOTNET_BUNDLE_EXTRACT_BASE_DIR':'dotnet-extract'}.items():
        environment[key]=str(temporary/name)
    environment['DOTNET_CLI_TELEMETRY_OPTOUT']='1'
    environment['DOTNET_NOLOGO']='1'
    environment['DOTNET_GENERATE_ASPNET_CERTIFICATE']='false'
    environment['DOTNET_ADD_GLOBAL_TOOLS_TO_PATH']='false'
    return environment


def guarded_run(build, name, command, timeout=None):
    """Monitor the owned process, disk space and execution deadline."""
    import threading
    from collections import deque
    path = run_path(build,name)
    if not command or (timeout is not None and timeout <= 0):
        raise ValueError('Expected a command and positive timeout')
    ticket = activity.require_dispatch(build, path, command)
    recovered = None
    with database(build,True) as db:
        db.execute('BEGIN IMMEDIATE');record=rows(db).get(name)
        if not record or record['status']!='active':
            raise ValueError('Command requires an active, idle managed task')
        if record.get('processPid'):
            if not activity.interrupted_owner(build, path, record, ticket):
                raise ValueError('Command requires an active, idle managed task')
            recovered = {k: record[k] for k in ('dispatchJob', 'dispatchPid', 'processPid', 'generation')}
            record['lastInterrupted'] = dict(recovered, resumedBy=ticket)
        if ticket is not None:
            record.update(dispatchJob=ticket, dispatchPid=os.getpid())
        record.update(processPid=-1,generation=record.get('generation',0)+1);save(db,name,record)
    process=None;job=None;reader=None;errors=[];truncated=[False];start=time.monotonic();reason=None
    try:
        temporary=real_path(path/'tmp');temporary.mkdir(exist_ok=True)
        environment=managed_environment(temporary)
        if activity.coordination(build):
            environment['AZURE_DISPATCH_SERIAL'] = '1'
            environment['CTEST_PARALLEL_LEVEL'] = '1'
            for key in list(environment):
                if key.startswith('AZURE_') and key.endswith('_CAPTURE_WORKERS'):
                    environment[key] = '1'
        kwargs=dict(cwd=Path(build).parent,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=environment)
        if os.name == 'nt':
            from .managed_windows_job import WindowsJob
            job = WindowsJob()
            kwargs['creationflags'] = subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP
            process = job.start(command, **kwargs)
        else:
            process = subprocess.Popen(command, start_new_session=True, **kwargs)
        with database(build,True) as db:
            current=rows(db)[name];current['processPid']=process.pid;save(db,name,current)
        def drain():
            tail=deque(maxlen=16);written=0;head_limit=15*2**20-256
            try:
                with real_path(path/'process.log').open('wb') as log:
                    for block in iter(lambda:process.stdout.read1(65536),b''):
                        if written<head_limit:
                            keep=block[:head_limit-written];log.write(keep);log.flush();written+=len(keep)
                            if len(keep)<len(block):truncated[0]=True;tail.append(block[len(keep):])
                        else:truncated[0]=True;tail.append(block)
                    if truncated[0]:
                        log.write(b'\n--- log capped at 16 MiB; retained tail ---\n')
                        for block in tail:log.write(block)
            except Exception as error:errors.append(str(error))
        reader=threading.Thread(target=drain,daemon=True);reader.start()
        from .artifact_budget import check
        while process.poll() is None:
            try:
                try:
                    result=check(build,run=path,planned=0,diagnostic=json.loads((path/'budget.json').read_text()).get('diagnostic',False))
                except sqlite3.OperationalError as error:
                    code = getattr(error, 'sqlite_errorcode', 0) & 255
                    if code not in (sqlite3.SQLITE_BUSY, sqlite3.SQLITE_LOCKED):
                        raise
                    # A deleting worker holds the index writer until its unlink commits.
                    # Continue sampling the live child and enforce capacity and deadline.
                    from .artifact_pressure import WRITE_RESERVE, shared_build
                    floor = WRITE_RESERVE if activity.coordination(shared_build(build)) else 1
                    result = dict(allowed=shutil.disk_usage(build).free >= floor, reasons=['insufficient-space'])
                if not result['allowed']:raise ValueError(','.join(result['reasons']))
                if errors:raise ValueError(errors[0])
                if timeout is not None and time.monotonic()-start>timeout:raise TimeoutError('Owned command time budget exceeded')
            except (OSError,ValueError,sqlite3.Error) as error:
                reason=str(error)
                if job is not None:
                    job.terminate(process)
                else:
                    import signal
                    os.killpg(process.pid,signal.SIGKILL)
                break
            time.sleep(1)
        process.wait(timeout=10)
        if job is not None:
            job.close()
        reader.join(timeout=10)
        if reader.is_alive():reason=reason or 'Foreground command left an output pipe open'
        if errors:reason=reason or errors[0]
        if not reason:
            try:
                final=check(build,run=path,planned=0,diagnostic=json.loads((path/'budget.json').read_text()).get('diagnostic',False))
                if not final['allowed']:reason=','.join(final['reasons'])
            except (OSError,ValueError) as error:reason=str(error)
    finally:
        if job is not None:
            job.close()
        if process and process.stdout:process.stdout.close()
        with database(build,True) as db:
            current=rows(db)[name]
            current['processPid']=None
            current.pop('dispatchJob', None)
            current.pop('dispatchPid', None)
            save(db,name,current)
    report=dict(status='budget-stopped' if reason else 'exited',exitCode=process.returncode,reason=reason,
                seconds=time.monotonic()-start,logTruncated=truncated[0],samplingSeconds=1,command=command,
                temporaryDirectory=str(temporary))
    if recovered:
        report['previousInterrupted'] = recovered
    write_json(metadata(build)/'process-receipts'/(name+'.json'),report)
    return report


def daily_managed(build, apply, busy, stop=None, queue_head=None):
    if not apply:
        return dict(maintain(build), batches=[], stopReason='preview')
    result = dict(status='idle', applied=True, items=[], batches=[])
    # A stale active tree can stay eligible after a failed ownership check.
    # Skip it only in this drain, allowing smaller tasks to reach the next batch.
    skipped = set()
    while True:
        if stop is not None and stop():
            result.update(status='target-reached',stopReason='target-reached')
            break
        if activity.occupied(busy):
            result.update(status='deferred-active-work', activeProcesses=busy, stopReason='active-work')
            break
        batch = maintain(build, apply=True, busy=busy, skip_runs=skipped)
        if batch['status'] == 'deferred-active-work':
            result.update(status=batch['status'], activeProcesses=batch['activeProcesses'], stopReason='active-work')
            break
        if batch['status'] == 'deferred-git-state-changed':
            result['batches'].append(batch)
            result['items'].extend(batch['items'])
            result.update(status=batch['status'], stopReason=batch['stopReason'])
            break
        if not batch['items']:
            result['stopReason'] = 'drained'
            if batch.get('candidates'):
                result.update(status='deferred', stopReason='eligibility-changed')
            break
        result['batches'].append(batch)
        result['items'].extend(batch['items'])
        skipped.update(Path(item['path']).name for item in batch['items'] if 'blocked' in item and 'path' in item)
        result['status'] = 'completed'
        if stop is not None and stop():
            result.update(status='target-reached',stopReason='target-reached')
            break
        if queue_head:
            waiting = queue_head()
            if waiting:
                result.update(status='deferred-queued-work',stopReason='queued-work',queuedJob=waiting)
                break
        busy = active_processes(Path(build).parent)
    if result['status'] == 'completed' and any('blocked' in item for item in result['items']):
        result['status'] = 'completed-with-blocked-items'
    return result


def clean_historical_runs(build, apply, busy, tracked=None, *, now=None, stop=None, max_batch=50):
    """Reclaim unindexed historical directories under build/runs once expired."""
    build = real_path(build)
    current = time.time() if now is None else now
    runs = real_path(build / 'runs')
    if not runs.is_dir():
        return dict(status='idle', applied=apply, items=[], logicalBytes=0, volumeFreedBytes=0, occupiedRuns=[], blocked=[])
    with database(build) as db:
        records = rows(db)
    references = protected_names(records, build=build, now=current) | activity.protected(build, records, now=current)
    candidates = []
    for path in sorted(runs.iterdir(), key=lambda p: p.name):
        if path.name in records or path.name in references:
            continue
        try:
            if is_link(path) or not path.is_dir():
                continue
        except OSError:
            continue
        if keep_active(path, now=current):
            continue
        marker = path / '.finished'
        try:
            ts = max(path.stat().st_mtime, marker.stat().st_mtime) if marker.is_file() else path.stat().st_mtime
        except OSError:
            continue
        if (current - ts) < POLICY['historicalRetentionDays'] * 86400:
            continue
        candidates.append(path)
    result = dict(status='preview' if not apply else 'idle', applied=apply,
                  candidates=[str(p) for p in candidates], items=[], logicalBytes=0,
                  volumeFreedBytes=0, occupiedRuns=[], blocked=[])
    if not apply or not candidates:
        return result
    if tracked is None:
        tracked = tracked_paths(build.parent)
    with maintenance_lock(build):
        for path in candidates[:max_batch]:
            if stop is not None and stop():
                result['status'] = 'target-reached'
                break
            if activity.occupied(busy, path.name):
                result['occupiedRuns'].append(path.name)
                continue
            try:
                if (tracked.protects(path) if isinstance(tracked, TrackedPaths)
                        else any(p == path or path in p.parents for p in tracked)):
                    raise ValueError('Tracked content is protected')
                with database(build) as db:
                    latest = rows(db)
                if path.name in latest or path.name in (protected_names(latest, build=build, now=current) | activity.protected(build, latest, now=current)):
                    continue
                if keep_active(path, now=current):
                    continue
                _, newest = inspect_tree(path)
                if current - newest < POLICY['historicalRetentionDays'] * 86400:
                    continue
                if activity.coordination(build) and activity.occupied(active_processes(build.parent), path.name):
                    result['occupiedRuns'].append(path.name)
                    continue
                free_before = shutil.disk_usage(build).free
                logical_bytes, _ = remove_artifact(build, path, tracked, apply=True)
                freed = None
                try:
                    freed = shutil.disk_usage(build).free - free_before
                    result['volumeFreedBytes'] += freed
                except OSError:
                    pass
                result['logicalBytes'] += logical_bytes
                result['items'].append(dict(path=str(path), logicalBytes=logical_bytes, volumeFreedBytes=freed))
                result['status'] = 'completed'
            except (OSError, ValueError) as error:
                result['blocked'].append(dict(path=str(path), error=str(error)))
        if result['blocked'] and result['status'] != 'target-reached':
            result['status'] = 'completed-with-blocked-items' if result['items'] else 'blocked'
    return result


def daily(build, apply=False, *, stop=None, queue_head=None):
    start = time.monotonic()
    reconciled = reconcile_index(build, apply=apply) if apply else None
    busy = active_processes(Path(build).parent) if apply else []
    result = daily_managed(build, apply, busy, stop, queue_head)
    report = dict(status=result['status'], reconciled=reconciled, managed=result, historical=None,
                  caches=None, pipelineCaches=None, assetCopies=None, externalStorageUsed=False)
    if result['stopReason'] not in {'active-work','git-state-changed','target-reached','queued-work'} and (stop is None or not stop()):
        report['historical'] = clean_historical_runs(build, apply, busy, stop=stop)
        if stop is None or not stop():
            from .artifact_pipeline_cache import clean as clean_pipelines
            report['pipelineCaches'] = clean_pipelines(build, apply=apply, stop=stop)
        if apply:
            from .artifact_asset_cleanup import clean as clean_assets
            from .artifact_cache_cleanup import clean as clean_cache
            for field, filename, clean in (
                ('assetCopies', 'asset-copy-cleanup-policy.json', clean_assets),
                ('caches', 'cache-cleanup-policy.json', clean_cache),
            ):
                if stop is not None and stop():
                    break
                config = metadata(build) / filename
                if config.is_file():
                    policy = json.loads(real_path(config).read_text(encoding='utf-8'))
                    outcome = clean(Path(build).parent, Path(policy['catalog']), Path(policy['lock']), apply=True, stop=stop)
                    report[field] = {k:v for k,v in outcome.items() if k != 'items'}
                    report[field]['files'] = len(outcome['items'])
                    if outcome['status'] == 'deferred-active-work':
                        report['status'] = outcome['status']
                        break
    report.update(volume_status(build))
    report['seconds']=time.monotonic()-start
    filename = 'daily-maintenance-latest.json' if stop is None else 'pressure-maintenance-latest.json'
    write_json(metadata(build)/filename,report)
    return report


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('mode', choices=['status','pressure','reconcile','maintain','daily','resume','restore','run'])
    parser.add_argument('--build', type=Path, default=Path(__file__).resolve().parents[3]/'build')
    parser.add_argument('--run')
    parser.add_argument('--apply', action='store_true')
    parser.add_argument('--timeout',type=float)
    parser.add_argument('--command',nargs=argparse.REMAINDER)
    args = parser.parse_args()
    try:
        if args.mode == 'status':
            result = status(args.build)
        elif args.mode == 'pressure':
            from .artifact_pressure import observe, recover
            result = recover(args.build) if args.apply else observe(args.build)
        elif args.mode == 'reconcile':
            result = reconcile_index(args.build, apply=args.apply)
        elif args.mode == 'maintain':
            busy = active_processes(args.build.parent) if args.apply else []
            result = daily_managed(args.build, args.apply, busy)
        elif args.mode=='daily':result=daily(args.build,args.apply)
        elif args.mode=='run':
            if not args.run or not args.command:parser.error('run requires --run and --command')
            result=guarded_run(args.build,args.run,args.command,args.timeout)
        else:
            if not args.run:
                parser.error('--run requires a task directory name')
            result = restore(args.build,args.run) if args.mode == 'restore' else resume(args.build,args.run) or dict(status='resumed')
        print(json.dumps(result, ensure_ascii=False, indent=2))
        return 2 if result.get('status') in {'blocked','budget-stopped'} else result.get('exitCode',0)
    except (OSError, ValueError, sqlite3.Error, zipfile.BadZipFile) as error:
        parser.exit(2, str(error)+'\n')


if __name__ == '__main__':
    raise SystemExit(main())
