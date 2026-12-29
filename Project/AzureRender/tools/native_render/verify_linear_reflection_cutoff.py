"""Verify paired Player captures and timing for the receiver roughness cutoff."""
import argparse
import json
from pathlib import Path
from statistics import median
import sys

import numpy as np
from PIL import Image

TOOLS = str(Path(__file__).resolve().parents[1])
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)
from fixtures import reflection_camera as fixture


def read(path):
    return json.loads(path.read_bytes())


def image(root, scene, take, variant, frame):
    path = root/scene/take/variant/'frames'/f'frame_{frame:06}.png'
    return np.asarray(Image.open(path).convert('RGB')).astype(int)


def compare_scene(baseline, candidate, scene, before, after):
    assert before['cameras'] == after['cameras'] and before['directions'] == after['directions']
    totals = dict(controlIdenticalFrames=0, eligibleMaximumByteDifference=0,
                  ineligibleProbeFallbackMaximumByteDifference=0)
    for variant in ('off', 'probe', 'projected'):
        for folder in ('motion', *(f'fixed-{frame}' for frame in fixture.CHECK_FRAMES)):
            source = baseline/scene/folder/variant/'frames'
            target = candidate/scene/folder/variant/'frames'
            names = sorted(path.name for path in source.glob('frame_*.png'))
            assert names and names == sorted(path.name for path in target.glob('frame_*.png'))
            assert all((source/name).read_bytes() == (target/name).read_bytes() for name in names), (scene, folder, variant)
            totals['controlIdenticalFrames'] += len(names)
    angles = np.asarray(after['directions'])
    cos_angle = np.dot(angles[0], angles[-1])/np.linalg.norm(angles[0])/np.linalg.norm(angles[-1])
    totals['rotationDegrees'] = float(np.degrees(np.arccos(np.clip(cos_angle,-1,1))))
    centers = []
    for frame in fixture.CHECK_FRAMES:
        masks = fixture.oracle(scene, after['cameras'][frame], forward=angles[frame])
        eligible = np.logical_or.reduce(masks[:-1])
        centers.append(np.array(np.where(masks[-1])).mean(axis=1))
        for take in ('motion', f'fixed-{frame}'):
            a = image(baseline, scene, take, 'linear', frame)
            b = image(candidate, scene, take, 'linear', frame)
            probe = image(candidate, scene, take, 'probe', frame)
            probe_with_ssr = image(candidate, scene, take, 'linear-probe', frame)
            totals['eligibleMaximumByteDifference'] = max(
                totals['eligibleMaximumByteDifference'], int(np.abs(a-b)[eligible].max()))
            totals['ineligibleProbeFallbackMaximumByteDifference'] = max(
                totals['ineligibleProbeFallbackMaximumByteDifference'],
                int(np.abs(probe-probe_with_ssr)[masks[-1]].max()))
    totals['ineligibleBandCenterTravelPixels'] = float(np.linalg.norm(centers[-1]-centers[0]))
    before_linear = before['aggregate']['algorithms']['linear']
    after_linear = after['aggregate']['algorithms']['linear']
    for kind in ('Motion','Fixed'):
        totals[f'{kind.lower()}EligibleHits'] = after_linear[f'eligible{kind}Hits']
        totals[f'{kind.lower()}EligibleBefore'] = before_linear[f'eligible{kind}Hits']
        totals[f'{kind.lower()}HighRoughnessSignalBefore'] = before_linear[f'ineligible{kind}Signal']
        totals[f'{kind.lower()}HighRoughnessSignalAfter'] = after_linear[f'ineligible{kind}Signal']
    totals['probeMaximumLodError'] = after['aggregate']['maximumProbeLodError']
    totals['probeMotionFixedLodDelta'] = after['aggregate']['maximumMotionFixedProbeLodDelta']
    return totals


def timing(root):
    results = {}
    for scene in fixture.LAYOUTS:
        for algorithm in ('linear','projected'):
            runs = {}
            for label in ('baseline','candidate'):
                rows = []
                for path in sorted((root/scene/algorithm).glob(f'*-{label}/timing.json')):
                    record = read(path)
                    assert record['samples'] >= 170 and (record['width'],record['height']) == (320,240)
                    work = record['cpuFrame']['workSamplesMs']
                    assert len(work) >= 170
                    reflection = next(row for row in record['gpuPassTimings']
                                      if row['name']=='character-compute-reflection')
                    assert reflection['samples'] >= 170
                    rows.append(dict(samples=record['samples'], gpuP50Ms=record['totalP50Ms'],
                                     gpuP95Ms=record['totalP95Ms'], capture=record['framePacing'],
                                     reflectionPassAverageMs=reflection['averageMs'],
                                     cpuWorkP50Ms=float(np.median(work[12:]))))
                assert len(rows) == 2
                keys = ('gpuP50Ms','gpuP95Ms','reflectionPassAverageMs','cpuWorkP50Ms')
                runs[label] = dict(takes=rows,median={key:median(row[key] for row in rows) for key in keys})
            results[f'{scene}-{algorithm}'] = runs
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    report = dict(schemaVersion=1, identity=read(args.run/'pair-identity.json'), scenes={})
    for mode in ('translation','rotation'):
        baseline, candidate = (args.run/'player'/mode/label for label in ('baseline','candidate'))
        before, after = (read(root/'summary.json') for root in (baseline,candidate))
        assert before['status'] == after['status'] == 'measured'
        assert before['playerSha256'] == after['playerSha256'] == report['identity']['playerSha256']
        assert before['motion'] == after['motion'] == mode and before['quality'] == after['quality']
        report['scenes'][mode] = {
            scene:compare_scene(baseline,candidate,scene,before['scenes'][scene],after['scenes'][scene])
            for scene in fixture.LAYOUTS}
    report['timing'] = timing(args.run/'timing')
    fixture.lab.write_json(args.output,report)
    for mode, scenes in report['scenes'].items():
        for scene, row in scenes.items():
            assert row['motionEligibleHits'] >= row['motionEligibleBefore'], (mode,scene,row)
            assert row['fixedEligibleHits'] >= row['fixedEligibleBefore'], (mode,scene,row)
            assert row['motionHighRoughnessSignalAfter'] <= row['motionHighRoughnessSignalBefore']*.01, (mode,scene,row)
            assert row['fixedHighRoughnessSignalAfter'] <= row['fixedHighRoughnessSignalBefore']*.01, (mode,scene,row)
            assert row['ineligibleProbeFallbackMaximumByteDifference'] <= 2, (mode,scene,row)
            assert row['probeMotionFixedLodDelta'] <= .05, (mode,scene,row)
            if mode == 'rotation':
                assert row['rotationDegrees'] >= 8.9 and row['ineligibleBandCenterTravelPixels'] > 10, (scene,row)
            print(mode,scene,row)


if __name__ == '__main__':
    main()
