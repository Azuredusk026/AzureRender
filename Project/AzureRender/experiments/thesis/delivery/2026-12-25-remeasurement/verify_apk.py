"""核对本轮签名 APK 的摘要与 AArch64 原生库的 16 KB 加载段。"""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import struct
import zipfile


def require(ok, message):
    if not ok:
        raise ValueError(message)


def alignments(blob):
    require(blob[:6] == b'\x7fELF\x02\x01' and struct.unpack_from('<H', blob, 18)[0] == 183, '架构')
    start = struct.unpack_from('<Q', blob, 32)[0]
    length, count = struct.unpack_from('<HH', blob, 54)
    require(length == 56 and start + length*count <= len(blob), '程序头')
    result = []
    for i in range(count):
        kind, _, offset, addr, _, size, _, align = struct.unpack_from('<IIQQQQQQ', blob, start+i*length)
        if kind == 1:
            require(offset+size <= len(blob) and align >= 16384 and align & (align-1) == 0
                    and (addr-offset) % align == 0, '加载段对齐')
            result.append(align)
    require(result, '无可加载的段')
    return result


def examine(file, plan):
    digest = sha256(file.read_bytes()).hexdigest()
    require(digest == json.loads(plan.read_bytes())['build']['binary'], '采集程序已改变')
    items = []
    with zipfile.ZipFile(file) as z:
        for row in z.infolist():
            if not row.filename.endswith('.so'):
                continue
            require(row.filename.startswith('lib/arm64-v8a/'), '库目录')
            require(row.compress_type == zipfile.ZIP_DEFLATED, '请单独核对未压缩库在 APK 内的对齐')
            blob = z.read(row)
            items.append(dict(file=row.filename, sha256=sha256(blob).hexdigest(),
                              ptLoadAlignments=alignments(blob)))
    require(len(items) == 5 and {Path(x['file']).name for x in items} ==
            {'libstudy.so', 'libhardware.so', 'libsync.so', 'libcutils.so', 'libtu.so'}, '原生库清单')
    return dict(apkSha256=digest, libraries=items)


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('plan', type=Path)
    args = parser.parse_args()
    print(json.dumps(examine(args.file, args.plan), indent=2))
