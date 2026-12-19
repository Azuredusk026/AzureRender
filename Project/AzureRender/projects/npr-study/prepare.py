"""Restore and verify the private character dependencies of this project locally."""
import argparse
import hashlib
import json
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SOURCE = ROOT.parents[1] / 'assets_private' / 'atrium-joint-production'


def checked_child(parent, path):
    candidate = (parent / path).resolve()
    if not candidate.is_relative_to(parent.resolve()) or candidate == parent.resolve():
        raise ValueError(f'Invalid relative file path: {path}')
    return candidate


def check(path, item):
    if (path.stat().st_size != item['bytes'] or
            hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']):
        raise ValueError(f'Asset fingerprint mismatch: {path}')


def restore(source=SOURCE, target=ROOT / 'assets' / 'local', verify_only=False):
    manifest = json.loads((ROOT / 'inputs.json').read_bytes())
    if manifest['schemaVersion'] != 1:
        raise ValueError('Unknown input manifest version')
    missing = {}
    seen = set()
    for item in manifest['files']:
        dst = checked_child(target, item['target'])
        if dst in seen:
            raise ValueError(f'Duplicate asset: {dst}')
        seen.add(dst)
        if dst.exists() or verify_only:
            check(dst, item)
        else:
            src = checked_child(source, item['source'])
            check(src, item)
            missing[dst] = (src, item)
    for dst, (src, item) in missing.items():
        dst.parent.mkdir(parents=True, exist_ok=True)
        with src.open('rb') as reader, dst.open('xb') as writer:
            shutil.copyfileobj(reader, writer)
        check(dst, item)
    return len(seen)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, default=SOURCE)
    parser.add_argument('--verify-only', action='store_true')
    args = parser.parse_args()
    print(restore(args.source, verify_only=args.verify_only), 'private inputs verified')
