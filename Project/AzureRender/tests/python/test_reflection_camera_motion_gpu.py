"""Measure Player reflection coverage and probe LOD during authored camera motion."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import math
from pathlib import Path
import re
import struct
import subprocess

import numpy as np
from PIL import Image

import test_screen_space_reflections_gpu as lab
from fixtures.reflection_camera import (
    FPS, FRAMES, CHECK_FRAMES, ROUGHNESS, EDGES, LAYOUTS, MIP_COLORS, RED_THRESHOLD, world,
    position, camera_angle, direction, basis, project, oracle,
)


def setup(root, layout, variant, fixed_pose=None, *, fixed_forward=None, rotate=False):
    project, _ = lab.prepare(root, dict(name='camera-'+layout, algorithm='projected'))
    assets = root/'assets'
    level_path = assets/'scene.azurelevel'
    level = json.loads(level_path.read_text())
    target, camera = level['nodes'][1:]
    camera_pose = camera['components']['azure.transform']['data']
    axis = 0 if layout == 'floor' else 1
    if fixed_forward is None:
        angle = math.degrees(camera_angle(layout, 0))
    else:
        angle = math.degrees(math.atan2(-fixed_forward[1-axis], -fixed_forward[2]))
    euler = [0., 0., 0.]
    euler[axis] = angle
    camera_pose.update(translation=(position(layout, 0) if fixed_pose is None else fixed_pose).tolist(),
                       rotation=euler)
    if fixed_pose is None:
        start, travel = (world(layout, LAYOUTS[layout][key]) for key in ('start', 'travel'))
        channel = 'translation'
        if rotate:
            channel = 'rotation'
            start, travel = euler, [0., 0., 0.]
            travel[axis] = LAYOUTS[layout]['turn']
        (assets/'camera.lua').write_text(
            'function init() self.elapsed=0 end\n'
            'function update(dt)\nself.elapsed=self.elapsed+dt\n'
            f'local frame=self.elapsed*{FPS}\n'
            'local blend=math.max(0,math.min(1,(frame-3)/5))\n'
            f"self:set('azure.transform','{channel}',{{"
            + ','.join(f'({a})+({b})*blend' for a, b in zip(start, travel)) + '})\nend\n',
            encoding='utf-8')
        camera['components']['azure.script'] = lab.component(
            'azure.script', dict(asset='assets:/camera.lua', enabled=True))

    target['components'].pop('azure.transform')
    data = LAYOUTS[layout]
    x, y, z = data['half_width'], data['height'], data['depth']
    h = data['half_height']
    source = dict(emissiveFactor=lab.SOURCE_RGB,
                  pbrMetallicRoughness=dict(baseColorFactor=[0, 0, 0, 1], metallicFactor=0))
    lab.gltf(assets/'target.gltf', world(layout, [[-x,y-h,z], [x,y-h,z], [x,y+h,z], [-x,y+h,z]]),
             [0, 0, 1], source)
    level['nodes'] = [target, camera]
    level['resources'] = [dict(id='target', asset='assets:/target.gltf')]
    (assets/'floor.gltf').unlink()
    for index, roughness in enumerate(ROUGHNESS):
        key = f'receiver-{index}'
        lo, hi = EDGES[index:index+2]
        corners = [[lo,0,4], [hi,0,4], [hi,0,-4], [lo,0,-4]]
        material = dict(pbrMetallicRoughness=dict(baseColorFactor=[.7,.7,.7,1],
                                                metallicFactor=1, roughnessFactor=roughness))
        lab.gltf(assets/f'{key}.gltf', world(layout, corners), world(layout, [0,1,0]), material)
        level['nodes'].append(dict(id=key, resourceId=key))
        level['resources'].append(dict(id=key, asset=f'assets:/{key}.gltf'))
    ssr = level['renderSettings']['screenSpaceReflection']
    ssr['enabled'] = variant in ('projected', 'linear', 'linear-probe')
    if variant.startswith('linear'):
        ssr['algorithm'] = 'linear'
    colors = MIP_COLORS if variant.endswith('probe') else np.zeros_like(MIP_COLORS)
    payload = bytearray(b'AZENV002'+struct.pack('<III', 128, 128, len(colors)))
    for mip, color in enumerate(colors):
        size = 128 >> mip
        payload.extend(struct.pack('<4e', *color, 1)*(size*size*6))
    (assets/'probe.azenv').write_bytes(payload)
    lab.write_json(level_path, level)
    return project


def capture(player, root, layout, variant, fixed_frame=None, fixed_pose=None, *,
            fixed_forward=None, rotate=False, resource_root=None, reuse=False):
    # Match both the sampled pose and the submission index, including the
    # ray jitter seed and the length of available reflection history.
    frame_count = FRAMES if fixed_frame is None else fixed_frame+1
    project = root/'project.azureproject'
    replay = root/'camera-actions.json'
    command = [str(player), '--project', str(project), '--width', str(lab.WIDTH),
               '--height', str(lab.HEIGHT), '--capture-fps', str(FPS),
               '--capture-dir', str(root/'frames'), '--capture-frames',
               str(frame_count), '--fixed-frame-step',
               '--qa-camera', 'scene', '--qa-light', 'scene', '--qa-isolation',
               'reflection', '--game-actions', str(replay), '--runtime-report', str(root/'runtime.json')]
    if resource_root is not None:
        command.extend(('--resource-root', str(resource_root)))
    if reuse:
        assert json.loads((root/'command.json').read_bytes()) == command, root
    else:
        setup(root, layout, variant, fixed_pose, fixed_forward=fixed_forward, rotate=rotate)
        lab.write_json(replay, dict(schemaVersion=1, actions=[]))
        lab.write_json(root/'command.json', command)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        with (root/'player.log').open('wb') as log:
            subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True,
                           timeout=90, startupinfo=startup)
    log = (root/'player.log').read_text(encoding='utf-8', errors='replace')
    assert not re.search(r'VUID-|Validation (?:Error|Warning)|\[validation warning\]|\[error\]', log, re.I), root
    assert 'Allocator after unload: buffers=0 images=0' in log, root
    state = json.loads((root/'runtime.json').read_text(encoding='utf-8-sig'))
    assert not state['presentationErrors'] and not state['scriptErrors'], root
    assert state['activeScripts'] == int(fixed_frame is None), root
    pose = position(layout, 0 if rotate else FRAMES-1) if fixed_pose is None else fixed_pose
    rendered = json.loads((root/'frames/capture_manifest.json').read_text(encoding='utf-8-sig'))
    assert np.allclose(rendered['qaCameraPosition'], pose, atol=2e-5), (root, rendered['qaCameraPosition'], pose)
    forward = direction(layout, FRAMES-1, rotate) if fixed_forward is None else fixed_forward
    assert np.allclose(rendered['qaCameraTarget'], pose+forward, atol=2e-5), root
    assert (rendered['sceneRenderWidth'], rendered['sceneRenderHeight']) == (lab.WIDTH, lab.HEIGHT), root
    route = state['routeFrames']
    assert [step['frame'] for step in route] == list(range(1, frame_count+1)), root
    cameras = np.asarray([step['camera'] for step in route])
    directions = np.asarray([step['target'] for step in route])-cameras
    assert np.allclose(cameras[-1], pose, atol=2e-5), root
    assert np.allclose(directions[-1], forward, atol=2e-5), root
    if fixed_pose is not None or rotate:
        assert np.allclose(cameras, pose, atol=2e-5), root
    else:
        authored = np.array([position(layout, frame) for frame in range(frame_count)])
        maximum_one_substep = np.linalg.norm(LAYOUTS[layout]['travel'])*FPS/(5*60)
        assert np.linalg.norm(cameras-authored, axis=1).max() <= maximum_one_substep+2e-5, (root, cameras)
    if rotate and fixed_pose is None:
        intended = np.array([direction(layout, frame, True) for frame in range(frame_count)])
        one_step = abs(math.radians(LAYOUTS[layout]['turn']))*FPS/(5*60)
        assert np.linalg.norm(directions-intended, axis=1).max() <= one_step+2e-5, (root, directions)
    else:
        assert np.allclose(directions, forward, atol=2e-5), root
    assert rendered['antiAliasing'] == 0, root
    if variant in ('projected', 'linear', 'linear-probe'):
        assert rendered['screenReflectionComputeActive'], root
        assert rendered['screenReflectionAlgorithm'] == variant.split('-')[0], root
        assert rendered['screenReflectionHistorySubmission'] == frame_count, root
        assert rendered['screenReflectionHistoryInputSubmission'] == frame_count-1, root
    else:
        assert not rendered['screenReflectionComputeActive'], root
    paths = sorted((root/'frames').glob('frame_*.png'))
    assert len(paths) == frame_count, root
    return [np.asarray(Image.open(path).convert('RGB')) for path in paths], cameras, directions


def lod(region):
    rgb = np.median(region, axis=0)
    if rgb.sum() < .02:
        return None
    # Read the red fraction independently of achromatic BRDF intensity.
    return float((rgb[0]/rgb.sum()*MIP_COLORS[0].sum()-MIP_COLORS[0,0])/.055)


def measure(layout, images, controls, cameras, directions):
    rows = []
    for frame, fixed in controls.items():
        camera = cameras[frame]
        masks = oracle(layout, camera, forward=directions[frame])
        motion_probe = lab.linear(images['probe'][frame])-lab.linear(images['off'][frame])
        fixed_probe = lab.linear(fixed['probe'])-lab.linear(fixed['off'])
        for index, (roughness, mask) in enumerate(zip(ROUGHNESS, masks)):
            assert mask.sum() >= 10, (layout, frame, index, int(mask.sum()))
            row = dict(frame=frame, camera=camera.tolist(), roughness=roughness, pixels=int(mask.sum()),
                       expectedProbeLod=np.floor(roughness*255+.5)/255*7,
                       motionProbeLod=lod(motion_probe[mask]), fixedProbeLod=lod(fixed_probe[mask]),
                       probeMeanRgbAbsoluteError=float(np.abs(motion_probe[mask]-fixed_probe[mask]).mean()))
            if 'linear-probe' in images:
                moving = np.abs(images['linear-probe'][frame].astype(int)-images['probe'][frame])[mask]
                stationary = np.abs(fixed['linear-probe'].astype(int)-fixed['probe'])[mask]
                row['probeFallback'] = dict(motionMaximumByteDifference=int(moving.max()),
                                            motionMeanByteDifference=float(moving.mean()),
                                            fixedMaximumByteDifference=int(stationary.max()),
                                            fixedMeanByteDifference=float(stationary.mean()))
            for algorithm in ('projected', 'linear'):
                moving = lab.red_signal(images[algorithm][frame], images['off'][frame])[mask]
                stationary = lab.red_signal(fixed[algorithm], fixed['off'])[mask]
                row[algorithm] = dict(meanMotionRed=float(moving.mean()), meanFixedRed=float(stationary.mean()),
                                      motionHitPixels=int((moving > RED_THRESHOLD).sum()),
                                      fixedHitPixels=int((stationary > RED_THRESHOLD).sum()),
                                      fixedOnly=int(((stationary > RED_THRESHOLD) & (moving <= RED_THRESHOLD)).sum()),
                                      motionOnly=int(((moving > RED_THRESHOLD) & (stationary <= RED_THRESHOLD)).sum()))
            rows.append(row)
    return rows


def summarize(rows):
    eligible = [row for row in rows if row['roughness'] < lab.SSR['maxRoughness']]
    ineligible = [row for row in rows if row['roughness'] >= lab.SSR['maxRoughness']]
    aggregate = {}
    for algorithm in ('projected', 'linear'):
        aggregate[algorithm] = dict(
            eligiblePixels=sum(row['pixels'] for row in eligible),
            eligibleMotionHits=sum(row[algorithm]['motionHitPixels'] for row in eligible),
            eligibleFixedHits=sum(row[algorithm]['fixedHitPixels'] for row in eligible),
            eligibleFixedOnly=sum(row[algorithm]['fixedOnly'] for row in eligible),
            eligibleMotionOnly=sum(row[algorithm]['motionOnly'] for row in eligible),
            ineligibleMotionSignal=sum(row[algorithm]['motionHitPixels'] for row in ineligible),
            ineligibleFixedSignal=sum(row[algorithm]['fixedHitPixels'] for row in ineligible))
    return dict(
        algorithms=aggregate,
        maximumMotionFixedProbeLodDelta=max(abs(row['motionProbeLod']-row['fixedProbeLod']) for row in rows),
        maximumProbeLodError=max(abs(row['motionProbeLod']-row['expectedProbeLod']) for row in rows),
        maximumMotionFixedProbeMeanRgbError=max(row['probeMeanRgbAbsoluteError'] for row in rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--player', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--resource-root', type=Path)
    parser.add_argument('--rotate', action='store_true')
    parser.add_argument('--with-linear-probe', action='store_true')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--prepare-only', action='store_true')
    mode.add_argument('--measure-existing', action='store_true')
    args = parser.parse_args()
    output, player = args.output.resolve(), args.player.resolve()
    variants = ('projected', 'linear', 'off', 'probe')
    if args.with_linear_probe:
        variants += ('linear-probe',)
    resource_root = args.resource_root.resolve() if args.resource_root else None
    if args.prepare_only:
        for name in LAYOUTS:
            setup(output/name, name, 'projected', rotate=args.rotate)
            for frame in CHECK_FRAMES:
                camera = position(name, 0 if args.rotate else frame)
                counts = [int(mask.sum()) for mask in oracle(
                    name, camera, forward=direction(name, frame, args.rotate))]
                assert min(counts) >= 10, (name, frame, counts)
                print(name, frame, counts)
        return
    report = dict(schemaVersion=1, status='running', playerSha256=lab.sha(player),
                  fps=FPS, frames=FRAMES, redSignalThreshold=RED_THRESHOLD,
                  motion='rotation' if args.rotate else 'translation',
                  quality=dict(width=lab.WIDTH, height=lab.HEIGHT, antiAliasing=0), scenes={})
    try:
        for name in LAYOUTS:
            motion = {variant:capture(player, output/name/'motion'/variant, name, variant,
                                       rotate=args.rotate, resource_root=resource_root,
                                       reuse=args.measure_existing)
                      for variant in variants}
            _, cameras, directions = motion['off']
            assert all(np.array_equal(poses, cameras) and np.array_equal(forwards, directions)
                       for _, poses, forwards in motion.values()), name
            images = {variant:take[0] for variant, take in motion.items()}
            controls = {frame:{variant:capture(player, output/name/f'fixed-{frame}'/variant,
                                                name, variant, frame, cameras[frame],
                                                fixed_forward=directions[frame] if args.rotate else None,
                                                rotate=args.rotate, resource_root=resource_root,
                                                reuse=args.measure_existing)[0][-1]
                               for variant in variants}
                        for frame in CHECK_FRAMES}
            bands = measure(name, images, controls, cameras, directions)
            report['scenes'][name] = dict(cameras=cameras.tolist(), directions=directions.tolist(),
                                          bands=bands, aggregate=summarize(bands))
            print(f'{name}: {len(report["scenes"][name]["bands"])} measured bands', flush=True)
        report['status'] = 'measured'
    except Exception as error:
        report.update(status='failed', error=repr(error))
        raise
    finally:
        lab.write_json(output/'summary.json', report)


if __name__ == '__main__':
    main()
