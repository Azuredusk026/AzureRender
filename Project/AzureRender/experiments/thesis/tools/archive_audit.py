"""Read-only block audit. Historical sphere results never share a series with the character project."""
import argparse
import gzip
import hashlib
import json
import statistics as stats
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
PATHS = ('traditional', 'subpasses', 'drlr')


def digest(data):
    return hashlib.sha256(data).hexdigest()


def summarize(blob, fingerprint, path, image):
    raw = gzip.decompress(blob)
    if digest(raw) != fingerprint:
        raise ValueError('Run fingerprint mismatch')
    data = json.loads(raw)
    gpu = data['gpuMs']
    cpu = data['cpuRecordingMs']
    if (path not in PATHS or path != data['path'] or data['warmup'] != 300 or
            len(gpu) != 1000 or len(cpu) != 1000 or not min(gpu) > 0 or
            data['validationEnabled'] or data['captureEnabled'] or data['validationErrors'] or
            any(data[k] != 1300 for k in ['geometryDraws', 'toonDraws', 'contourDraws']) or
            data['nextSubpassCalls'] != 1300 * (path == 'subpasses') or
            data['beginRenderingCalls'] != 1300 * (path == 'drlr')):
        raise ValueError(f'Unexpected workload for {path}')
    mean = stats.fmean(gpu)
    first = stats.fmean(gpu[:200])
    last = stats.fmean(gpu[-200:])
    return dict(condition=[data[k] for k in ('width', 'height', 'complexity')], image=image,
                rawSha256=fingerprint, gpuMs=mean, cpuUs=stats.fmean(cpu) * 1000,
                varianceMs2=stats.variance(gpu), cv=stats.stdev(gpu) / mean,
                firstMs=first, lastMs=last, driftPercent=(last / first - 1) * 100)


def describe(blocks):
    comparisons = {}
    for left, right in [('subpasses', 'traditional'), ('drlr', 'traditional'), ('drlr', 'subpasses')]:
        pairs = [(b[left], b[right]) for b in blocks.values()]
        changes = [(x['gpuMs'] / y['gpuMs'] - 1) * 100 for x, y in pairs]
        comparisons[left + '/' + right] = dict(
            medianPercent=stats.median(changes),
            fasterBlocks=sum(x < 0 for x in changes),
            medianCpuDeltaUs=stats.median(x['cpuUs'] - y['cpuUs'] for x, y in pairs),
            lowerVariance=sum(x['varianceMs2'] < y['varianceMs2'] for x, y in pairs),
            lowerCv=sum(x['cv'] < y['cv'] for x, y in pairs))
    drift = sum(abs(t['driftPercent']) > 10 for block in blocks.values() for t in block.values())
    return dict(blocks=len(blocks), driftRuns=drift, comparisons=comparisons)


def audit(archive, replication):
    sources = {'pixel6': {}, 'rtx4060': {}, 'pixel7': {}}

    def insert(device, number, path, record):
        block = sources[device].setdefault(number, {})
        if path in block:
            raise ValueError('Multiple accepted attempts')
        block[path] = record

    with zipfile.ZipFile(archive) as bundle:
        old = bundle.read('frozen/formal-index.json')
        for run in json.loads(old)['accepted']:
            sample = summarize(bundle.read('frozen/' + run['raw']), run['rawSha256'],
                               run['path'], run['imageSha256'])
            insert(run['device'], run['block'], run['path'], sample)

    new = (replication / 'index.json').read_bytes()
    for block in json.loads(new):
        if not block['accepted']:
            continue
        for run in block['runs']:
            if not run['accepted']:
                raise ValueError('Incomplete accepted block')
            raw = (replication / run['raw']).read_bytes()
            insert('pixel7', block['block'], run['path'],
                   summarize(raw, run['sha256'], run['path'], run['image']))

    for device, expected in [('pixel6', 14), ('rtx4060', 16), ('pixel7', 20)]:
        if len(sources[device]) != expected:
            raise ValueError(f'Archive differs for {device}')
        for block in sources[device].values():
            if set(block) != set(PATHS) or len({(tuple(v['condition']), v['image']) for v in block.values()}) != 1:
                raise ValueError('Invalid pairing or final image mismatch')
    matched = {}
    for k, original in sources['pixel6'].items():
        other = sources['pixel7'][k]
        if (list(original) != list(other) or other['traditional']['image'] != original['traditional']['image']
                or other['traditional']['condition'] != original['traditional']['condition']):
            raise ValueError('Matched runs differ in order, condition or image')
        matched[k] = other
    return dict(schemaVersion=1, workload='sphere', indexSha256=[digest(old), digest(new)],
                postHocWindowFrames=200, postHocDriftThresholdPercent=10,
                byDevice={k: describe(v) for k, v in sources.items()},
                pixel7MatchedToPixel6=describe(matched), blocks=sources)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, default=HERE / 'delivery/2026-12-13/DMT2309242_Evidence.zip')
    parser.add_argument('--replication', type=Path, default=HERE / 'evidence/2026-12-19-pixel7')
    parser.add_argument('--output', type=Path, required=True)
    options = parser.parse_args()
    report = audit(options.archive, options.replication)
    with options.output.open('x', encoding='utf8', newline='\n') as stream:
        json.dump(report, stream, allow_nan=False, indent=2)
        stream.write('\n')
    for label, group in report['byDevice'].items():
        print(label, group['blocks'], group['driftRuns'], {
            k: round(v['medianPercent'], 3) for k, v in group['comparisons'].items()})
