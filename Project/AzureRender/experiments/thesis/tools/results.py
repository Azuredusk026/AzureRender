"""从审计通过的独立批次导出答辩视图。历史数据只在临时副本复算。"""
from argparse import ArgumentParser
from collections import defaultdict
import gzip
import hashlib
import json
import math
from pathlib import Path
import re
import shutil
from statistics import fmean
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def pixel7(temp):
    with TemporaryDirectory(dir=temp) as staging:
        copy = Path(staging)
        archive = copy/'evidence'/'2026-12-19-pixel7'
        shutil.copytree(ROOT/'evidence'/archive.name, archive)
        source = Path('evidence/2026-11-12-pixel6/formal-plan.json')
        (copy/source.parent).mkdir()
        shutil.copyfile(ROOT/source, copy/source)
        (copy/'tools').mkdir()
        for tool in ('audit_experiment.py', 'analysis.py'):
            shutil.copyfile(ROOT/'tools'/tool, copy/'tools'/tool)
        subprocess.run([sys.executable, '-B', str(archive/'verify.py')], check=True)
        index = json.loads((archive/'index.json').read_bytes())
        env = {r['raw']: dict(r, position=n)
               for block in index if block['accepted']
               for n, r in enumerate(block['runs'], 1)}
        runs, groups, raw, pairs = {}, defaultdict(dict), {}, []
        for item in json.loads((archive/'run-summary.json').read_bytes()):
            file = item['raw']
            uid = file.removesuffix('.json.gz')
            raw[uid] = gzip.decompress((archive/file).read_bytes())
            runs[uid] = dict(env[file], mean=item['gpu']['meanMs'])
            groups[item['block']][item['path']] = uid
        for block, records in groups.items():
            r = json.loads(raw[records['traditional']])
            for a, b in [('traditional','subpasses'), ('traditional','drlr'), ('subpasses','drlr')]:
                pairs.append(dict(group=r['complexity'], width=r['width'], height=r['height'],
                                  left=records[a], right=records[b], baseline=a, variant=b, block=block,
                                  ms=runs[records[a]]['mean'] - runs[records[b]]['mean']))
        return dict(device='Pixel 7 / Mali-G710', batch=archive.name, runs=runs,
                    pairs=pairs, drift=None), raw.__getitem__


def snapshot(env, historical):
    t, f = env.get('temperature'), env.get('clock')
    temperature = '—' if t is None else f'{float(t) / (10 if historical else 1):.1f} °C'
    return temperature + (' / —' if f is None else f' / {f} MHz')


def export(study, read, historical, out, rows, fixture):
    def side(uid):
        if not re.fullmatch(r'[\w.-]+', uid):
            raise ValueError(uid)
        r, data = study['runs'][uid], read(uid)
        digest = sha(data)
        if digest != r['sha256']:
            raise ValueError(f'{uid}: digest mismatch')
        item = json.loads(data)
        times = item['gpuMs']
        if not math.isclose(fmean(times), r['mean'], abs_tol=1e-9) or not all(
                math.isfinite(t) and t > 0 for t in times):
            raise ValueError(f'{uid}: invalid GPU timings')
        (out/'raw'/f'{digest}.json').write_bytes(data)
        return [uid, digest, r['mean'], r['position'], snapshot(r['before'], historical),
                snapshot(r['after'], historical), len(times), item['driverVersion'],
                ', '.join(f'{t:.4f}' for t in times[:5])]

    seen = set()
    source = '测试夹具' if fixture else '历史归档' if historical else '核验结果'
    scene = '过程球体' if historical else 'Flight Helmet'
    for p in study['pairs']:
        key = (p['left'], p['right'])
        if key in seen or key[0] == key[1]:
            raise ValueError(f'duplicate pair: {key}')
        seen.add(key)
        a, b = map(side, key)
        if not math.isclose(a[2] - b[2], p['ms'], abs_tol=1e-8):
            raise ValueError(f'{key}: difference mismatch')
        label = [source, scene, study['device'], study['batch'], f"{p['width']} × {p['height']}",
                 p['group'], p['baseline'], p['variant'],
                 '未记录' if study['drift'] is None else f"{study['drift']:.2%}"]
        fields = list(map(str, label + [p['block']] + a + b))
        if any(not field or re.search(r'[\t\r\n]', field) for field in fields):
            raise ValueError('invalid field')
        rows.append('\t'.join(fields))


def main():
    parser = ArgumentParser()
    parser.add_argument('--study', type=Path, action='append', default=[])
    parser.add_argument('--pixel7', action='store_true')
    parser.add_argument('--fixture', action='store_true', help='用历史数据测试界面，显式标注测试夹具')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--temp', type=Path, required=True)
    parser.add_argument('--previews', type=Path, required=True)
    args = parser.parse_args()
    if args.out.exists():
        parser.error('output already exists')
    if not args.study and not (args.pixel7 or args.fixture):
        parser.error('no evidence')
    with TemporaryDirectory(dir=args.temp) as staging:
        out = Path(staging)/'results'
        (out/'raw').mkdir(parents=True)
        rows, batches = [], set()
        for root in args.study:
            from study import audit
            study = audit(root)
            if study['batch'] in batches:
                raise ValueError('duplicate study batch')
            batches.add(study['batch'])
            export(study, lambda uid: (root/'raw'/f'{uid}.json').read_bytes(), False, out, rows, args.fixture)
        if args.pixel7 or args.fixture:
            export(*pixel7(args.temp), True, out, rows, args.fixture)
        if not rows:
            raise ValueError('no audited pairs')
        from PIL import Image
        images = []
        for key, file in [('sphere', 'sphere-drlr/image.ppm'), ('A', 'helmet/A-traditional.png'),
                          ('C', 'helmet/C-traditional.png')]:
            with Image.open(args.previews/file) as image:
                image.thumbnail((320, 180))
                image.save(out/f'{key}.png')
                images.append(sha((out/f'{key}.png').read_bytes()))
        payload = ('azure-results-1\t' + '\t'.join(images) + '\n' + '\n'.join(rows) + '\n').encode()
        (out/'pairs.tsv').write_bytes(payload)
        (out/'pairs.sha256').write_text(sha(payload), encoding='ascii')
        out.rename(args.out)
        print(f'{len(rows)} audited pairs in {args.out}')


if __name__ == '__main__':
    main()
