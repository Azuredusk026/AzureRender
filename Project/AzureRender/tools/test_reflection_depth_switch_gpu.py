"""Replay an achromatic source-depth switch in both Player reflection paths."""

import argparse
from functools import partial
import json
from pathlib import Path

import numpy as np

import test_reflection_disocclusion_gpu as disocclusion
from test_reflection_disocclusion_gpu import lab, mirror


LAYOUT = 'floor'
NEAR_OFFSET = .55
FAR_OFFSET = -.55
BLOCKER_SCALE = .35
SWITCH_TIME = 5.0 / mirror.FPS
THRESHOLD = disocclusion.COLOR_THRESHOLD
SCENARIOS = ('near', 'far', 'switch')
ALGORITHMS = ('linear', 'projected')
VARIANTS = ('beauty', 'off', *ALGORITHMS)
FAILURE_METRICS = ('oldLike', 'historyDirectedResidual', 'missing', 'stableMissing', 'stableChanged')


def blocker_corners():
    source = mirror.LAYOUTS[LAYOUT]
    half_width = disocclusion.HALF_WIDTH
    half_height = source['half_height']
    height, depth = source['height'], source['depth']
    return [[-half_width, height - half_height, depth],
            [half_width, height - half_height, depth],
            [half_width, height + half_height, depth],
            [-half_width, height + half_height, depth]]


def setup(root, layout, rotate, algorithm, *, scenario):
    mirror.setup(root, layout, algorithm, mirror.position(layout, 0))
    assets = root / 'assets'
    level_path = assets / 'scene.azurelevel'
    level = json.loads(level_path.read_bytes())
    blocker = dict(emissiveFactor=[channel * BLOCKER_SCALE for channel in lab.SOURCE_RGB],
                   pbrMetallicRoughness=dict(baseColorFactor=[0, 0, 0, 1], metallicFactor=0,
                                             roughnessFactor=1))
    lab.gltf(assets / 'depth-blocker.gltf', blocker_corners(), [0, 0, 1], blocker)
    prefix = 'function init() self.elapsed=0 end\nfunction update(dt)\n'
    (assets / 'depth-switch.lua').write_text(
        prefix + 'self.elapsed=self.elapsed+dt\n'
        + f'local z = self.elapsed >= {SWITCH_TIME:.16g} and {FAR_OFFSET} or {NEAR_OFFSET}\n'
        + "self:set('azure.transform','translation',{0,0,z})\nend\n", encoding='utf-8')
    components = {'azure.transform': lab.component('azure.transform', dict(
        translation=[0, 0, FAR_OFFSET if scenario == 'far' else NEAR_OFFSET]))}
    components['azure.script'] = lab.component(
        'azure.script', dict(asset='assets:/depth-switch.lua', enabled=scenario == 'switch'))
    level['resources'].append(dict(id='depth-blocker', asset='assets:/depth-blocker.gltf'))
    level['nodes'].append(dict(id='depth-blocker', resourceId='depth-blocker',
                               components=components))
    lab.write_json(level_path, level)


def geometry(camera, direction):
    source = mirror.LAYOUTS[LAYOUT]
    points, valid = disocclusion.receiver_points(LAYOUT, camera, direction)
    ray = (points - camera) * [1, -1, 1]
    with np.errstate(divide='ignore', invalid='ignore'):
        target_distance = (source['depth'] - points[..., 2]) / ray[..., 2]
        near_distance = (source['depth'] + NEAR_OFFSET - points[..., 2]) / ray[..., 2]
        target = points + target_distance[..., None] * ray
        near = points + near_distance[..., None] * ray
    margin = disocclusion.GEOMETRY_MARGIN
    targets = (valid & (target_distance > 0) & (np.abs(target[..., 0]) < source['half_width'] - .09)
               & (np.abs(target[..., 1] - source['height']) < source['half_height'] - .07)
               & (points[..., 0] < mirror.EDGES[-2] - margin))
    blocker_distance = np.abs(near[..., 0])
    in_height = np.abs(near[..., 1] - source['height']) < source['half_height'] - margin
    in_front = (near_distance > 0) & (near_distance < target_distance)
    switch = targets & in_front & in_height & (blocker_distance < disocclusion.HALF_WIDTH - margin)
    stable = targets & (blocker_distance > disocclusion.HALF_WIDTH + margin)
    return switch, stable


def detect_switch(takes):
    """Use visible opaque silhouettes to witness the actual transition frame."""
    state = []
    for current, near, far in zip(takes['switch'], takes['near'], takes['far'], strict=True):
        current, near, far = (image.astype(np.int16) for image in (current, near, far))
        witness = np.abs(near - far).max(axis=-1) > 8
        assert witness.sum() >= 50, 'Opaque depth controls do not separate in the Player image'
        near_error = np.abs(current[witness] - near[witness]).mean()
        far_error = np.abs(current[witness] - far[witness]).mean()
        assert min(near_error, far_error) < 2 and max(near_error, far_error) > 8, (
            'Ambiguous opaque depth state', len(state), near_error, far_error)
        state.append(far_error < near_error)
    assert state == sorted(state) and any(state) and not all(state), state
    first_far = state.index(True)
    assert abs(first_far - SWITCH_TIME * mirror.FPS) <= 1 and first_far + 2 < len(state), state
    return first_far


def classify(signal, near, far, switched, stable):
    missing = signal <= THRESHOLD
    near_error = np.abs(signal - near)
    far_error = np.abs(signal - far)
    old_like = (near_error + THRESHOLD < far_error) & ~missing
    history_directed = (signal - far) * np.sign(near - far) > THRESHOLD
    return dict(eligible=int(switched.sum()),
                oldLike=int(np.count_nonzero(switched & old_like)),
                historyDirectedResidual=int(np.count_nonzero(switched & history_directed)),
                missing=int(np.count_nonzero(switched & missing)),
                stableEligible=int(stable.sum()),
                stableMissing=int(np.count_nonzero(stable & missing)),
                stableChanged=int(np.count_nonzero(stable & (far_error > THRESHOLD))))


def measure(images, cameras, directions):
    first_far = detect_switch({scenario: images[scenario]['beauty'] for scenario in SCENARIOS})
    switched, stable = geometry(cameras[first_far], directions[first_far])
    assert np.allclose(cameras, cameras[first_far], atol=2e-5)
    assert np.allclose(directions, directions[first_far], atol=2e-5)
    signals = {
        scenario: {algorithm: lab.red_signal(images[scenario][algorithm], images[scenario]['off'])
                   for algorithm in ALGORITHMS}
        for scenario in SCENARIOS
    }
    rows = []
    for frame in range(first_far - 1, first_far + 3):
        near = {algorithm: signals['near'][algorithm][frame] for algorithm in ALGORITHMS}
        far = {algorithm: signals['far'][algorithm][frame] for algorithm in ALGORITHMS}
        shared_switch = switched.copy()
        shared_stable = stable.copy()
        for algorithm in ALGORITHMS:
            shared_switch &= (near[algorithm] > THRESHOLD) & (far[algorithm] - near[algorithm] > 4 * THRESHOLD)
            shared_stable &= (far[algorithm] > THRESHOLD) & (np.abs(near[algorithm] - far[algorithm]) <= THRESHOLD)
        assert shared_switch.sum() >= 20 and shared_stable.sum() >= 20, (
            'Insufficient shared samples', frame, int(shared_switch.sum()), int(shared_stable.sum()))
        results = {}
        for algorithm in ALGORITHMS:
            current = signals['switch'][algorithm][frame]
            previous, target = near[algorithm], far[algorithm]
            if frame < first_far:
                previous, target = target, previous
            results[algorithm] = classify(current, previous, target, shared_switch, shared_stable)
        rows.append(dict(frame=frame, age=frame-first_far, results=results))
    return dict(schemaVersion=1, threshold=THRESHOLD, firstFarFrame=first_far,
                geometricSwitchPixels=int(switched.sum()), geometricStablePixels=int(stable.sum()), frames=rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--player', type=Path)
    parser.add_argument('--resources', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--prepare-only', action='store_true')
    mode.add_argument('--measure-existing', action='store_true')
    args = parser.parse_args()
    if not args.prepare_only and (args.player is None or args.resources is None):
        parser.error('--player and --resources are required for capture and scoring')
    camera = mirror.position(LAYOUT, 0)
    direction = mirror.direction(LAYOUT)
    switched, stable = geometry(camera, direction)
    assert switched.sum() >= 20 and stable.sum() >= 20 and not np.any(switched & stable)

    images = {}
    pose = None
    for scenario in SCENARIOS:
        inputs = partial(setup, scenario=scenario)
        images[scenario] = {}
        for variant in VARIANTS:
            output = args.output / scenario / variant
            if args.prepare_only:
                inputs(output, LAYOUT, False, 'off' if variant == 'beauty' else variant)
                continue
            capture, cameras, directions = disocclusion.capture(
                args.player, output, LAYOUT, False, variant, args.resources,
                reuse=args.measure_existing, setup_fixture=inputs,
                active_scripts=int(scenario == 'switch'))
            if pose is None:
                pose = (cameras, directions)
            else:
                assert np.array_equal(cameras, pose[0]) and np.array_equal(directions, pose[1])
            images[scenario][variant] = capture

    if args.prepare_only:
        print(f'Prepared 12 projects with {int(switched.sum())} switch and {int(stable.sum())} stable pixels')
        return
    summary = measure(images, *pose)
    summary['playerSha256'] = lab.sha(args.player)
    summary['resources'] = {shader: lab.sha(args.resources / 'shaders' / shader) for shader in (
        'reflection_temporal_packed.comp.spv', 'reflection_temporal_float.comp.spv',
        'projected_reflection_trace.comp.spv', 'reflection_spatial_filter.comp.spv')}
    lab.write_json(args.output / 'summary.json', summary)
    failures = [(row['frame'], algorithm, entry) for row in summary['frames']
                for algorithm, entry in row['results'].items()
                if any(entry[key] for key in FAILURE_METRICS)]
    if failures:
        parser.exit(1, f'Reflection history gate failed: {failures}\n')
    print(f'Both paths passed at fixture frame {summary["firstFarFrame"]}')


if __name__ == '__main__':
    main()
