"""Verify projected hair through Player scene lights and exact pixel rays.

Preparation writes twelve self-contained cases and CPU expectations. GPU
execution is explicit; preparation never launches Player. The fixed .008
linear RGB budget includes 8-bit sRGB output quantization. This verifies the
host contract, not the uncaptured native main-light virtual-direction globals.
"""
import engine_paths
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np
from PIL import Image
from fixtures.projected_hair import (
    SIZE, FOV, CAMERA, BUDGET, LIGHT_INTENSITY, CONTROL, RAMP_ROWS, RAMP, linear, normalized,
    rotation, cases, samples, ramp_sample, expectation, image_uri, model, prepare,
)


def preflight(prepared):
    values = {name: np.asarray([sample['linearRgb'] for sample in data]) for name, data in prepared.items()}
    assert np.max(values['baseline']) > .02
    assert np.max(np.abs(values['baseline'] - values['reverse-light'])) > .02
    assert np.max(values['zero-parameters']) == 0
    assert np.max(values['secondary-directional'][:16, :2]) == 0
    assert np.min(values['secondary-directional'][:16, 2]) > .2
    assert np.max(values['secondary-local'][:16]) == 0
    assert np.max(values['secondary-local'][16:]) > .005  # positive local-light control
    assert np.max(np.abs(values['split-normals'][:16] - values['baseline'][:16])) == 0
    assert np.max(np.abs(values['split-normals'][16:] - values['baseline'][16:])) > .01
    for name in ('mirrored', 'rotated', 'fixed'):
        assert np.max(np.abs(values[name] - values['baseline'])) < 1e-12
    for name in ('dark', 'disabled'): assert np.max(values[name]) == 0
    assert np.max(np.abs(values['linear-control'] - linear(CONTROL[:3]))) == 0
    assert np.array_equal(values['frame-identity'],values['baseline'])
    assert np.max(np.abs(values['frame-turned']-values['baseline']))>.01
    assert np.array_equal(values['frame-turned'],values['frame-turned-fixed'])
    assert np.array_equal(values['virtual-main'],values['virtual-fixed'])
    assert np.max(np.abs(values['virtual-main']-values['virtual-control']))>.01
    assert np.max(values['virtual-zero-gain'])==0
    assert np.array_equal(values['fractional-frame'],values['fractional-frame-mirrored'])
    assert np.max(np.abs(values['tangent-normal']-values['tangent-normal-control']))>.01
    assert np.array_equal(values['tangent-normal'],values['tangent-normal-fixed'])


def capture(player, case, project, root, expected, require_validation):
    command = [str(player.resolve()), '--project', str(project.resolve()), '--width', str(SIZE), '--height', str(SIZE),
        '--capture-dir', str((root / 'frames').resolve()), '--capture-frames', '1', '--fixed-frame-step',
        '--qa-camera', 'scene', '--qa-light', 'scene', '--qa-isolation', 'albedo' if case['control'] else 'hair-kk',
        '--runtime-report', str((root / 'runtime.json').resolve())]
    if case['fixed']: command += ['--disable-bindless', '--disable-compute-skinning', '--disable-parallel-recording']
    if case['disabled']: command += ['--qa-effect', 'hair-kk', '--qa-effect-state', 'disabled']
    (root / 'command.json').write_text(json.dumps(command, indent=2), encoding='utf8')
    with (root / 'player.log').open('w', encoding='utf8') as stream:
        subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=120)
    log = (root / 'player.log').read_text(encoding='utf8', errors='replace')
    assert not re.search(r'VUID-|Validation Error|Validation Warning|\[error\]', log), case['name']
    assert 'Allocator after unload: buffers=0 images=0' in log, case['name']
    validation = 'Validation layer: enabled' in log
    assert validation or not require_validation, 'This batch requires the validation layer'
    runtime = json.loads((root / 'runtime.json').read_text())
    assert not runtime['scriptErrors'] and not runtime['presentationErrors'], case['name']
    frame = root / 'frames/frame_000000.png'
    pixels = np.asarray(Image.open(frame).convert('RGB'))
    assert pixels.shape == (SIZE, SIZE, 3), case['name']
    measured = np.asarray([linear(pixels[sample['pixel'][1], sample['pixel'][0]]) for sample in expected])
    wanted = np.asarray([sample['linearRgb'] for sample in expected])
    error = np.abs(measured - wanted)
    maximum = float(error.max())
    report = {'name': case['name'], 'validationEnabled': validation, 'allocatorAfterUnload': {'buffers': 0, 'images': 0},
        'image': str(frame.resolve()), 'imageSha256': hashlib.sha256(frame.read_bytes()).hexdigest(),
        'maximumLinearError': maximum, 'linearErrorBudget': BUDGET,
        'leftMeasuredMean': measured[:16].mean(axis=0).tolist(), 'rightMeasuredMean': measured[16:].mean(axis=0).tolist(),
        'sampledRampRows': sorted({row for sample in expected for row in sample['rampRows']})}
    (root / 'measurement.json').write_text(json.dumps(report, indent=2), encoding='utf8')
    assert maximum <= BUDGET, f"{case['name']}: exact pixel-ray error {maximum} exceeds {BUDGET}"
    if case['name'] in ('zero-parameters', 'dark', 'disabled'):
        assert np.max(measured) == 0, f"{case['name']}: manufactured direct highlight energy"
    if case['name'] == 'secondary-local':
        assert np.max(measured[:16]) == 0, 'Local lights must contribute only the primary lobe'
    return report, pixels


def run(player, output, *, prepare_only=False, require_validation=False):
    output.mkdir(parents=True, exist_ok=False)
    definitions = cases()
    prepared, projects = {}, {}
    for case in definitions:
        projects[case['name']], prepared[case['name']] = prepare(case, output / case['name'])
    preflight(prepared)
    summary = {'schemaVersion': 1, 'status': 'prepared', 'caseCount': len(definitions), 'captures': [],
        'maximumLinearError': BUDGET, 'outputEncoding': 'sRGB', 'cpuPreflightPassed': True,
        'rayContract': {'camera': CAMERA.tolist(), 'fieldOfView': FOV, 'planeZ': 0, 'size': [SIZE, SIZE]},
        'limitations': ['Main-light blend and object gain use explicit material inputs; captured shadow-field derivation is separate.',
            'This suite validates the explicit host projected-ramp contract and actual scene lights.',
            'Native SPECULAR_LINE and runtime object-frame equivalence require separate evidence.',
            'Prepared CPU expectations are not GPU execution evidence.']}
    report_path = output / 'summary.json'
    if not prepare_only:
        summary.update(player=str(player.resolve()), playerSha256=hashlib.sha256(player.read_bytes()).hexdigest())
        frames = {}
        try:
            for case in definitions:
                print(json.dumps({'capture': case['name'], 'status': 'starting'}), flush=True)
                record, pixels = capture(player, case, projects[case['name']], output / case['name'],
                                         prepared[case['name']], require_validation)
                summary['captures'].append(record)
                frames[case['name']] = pixels
            difference = int(np.abs(frames['fixed'].astype(int) - frames['baseline'].astype(int)).max())
            summary['fixedPathMaximumByteDifference'] = difference
            assert difference == 0, 'Fixed and bindless descriptor paths differ'
            summary['status'] = 'passed'
        except Exception as error:
            summary.update(status='failed', failure=str(error))
            raise
        finally:
            report_path.write_text(json.dumps(summary, indent=2), encoding='utf8')
    else:
        report_path.write_text(json.dumps(summary, indent=2), encoding='utf8')
    print(json.dumps({'status': summary['status'], 'caseCount': len(definitions), 'summary': str(report_path.resolve())}))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--prepare-only', action='store_true')
    parser.add_argument('--require-validation', action='store_true')
    args = parser.parse_args()
    if not args.prepare_only and args.executable is None:
        parser.error('--executable is required for GPU execution')
    if args.output:
        run(args.executable, args.output.resolve(), prepare_only=args.prepare_only,
            require_validation=args.require_validation)
    else:
        runs = engine_paths.ROOT / 'build/runs'
        runs.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='projected-hair-', dir=runs) as temporary:
            run(args.executable, Path(temporary) / 'capture', prepare_only=args.prepare_only,
                require_validation=args.require_validation)
