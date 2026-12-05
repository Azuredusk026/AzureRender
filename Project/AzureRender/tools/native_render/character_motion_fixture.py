"""Generate and verify an original AzureRender locomotion and head-chain fixture."""

import argparse
import base64
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from create_third_person_project import SOURCE, create
from locomotion_blend_lab import add_fast_clip


DURATIONS = (1.0, 1.0, 0.5)
# Degrees about local axes. Each channel has a distinct phase and amplitude.
MOTION = {
    'root': (1, (2, 6, 9), 0.0),
    'hips': (2, (2, 8, 13), 0.13),
    'spine': (1, (3, 12, 17), 0.27),
    'neck': (0, (3, 9, 15), 0.42),
    'head': (1, (5, 16, 24), 0.59),
}
ROUTE = ((0.4, 87, True), (1.2, 340, True), (2.0, 87, False),
         (2.0, 340, False), (2.05, 68, True), (2.4, 68, False))


def save_json(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')


def append_quaternions(doc, rotations):
    payload = struct.pack(f'<{len(rotations)*4}f', *(value for row in rotations for value in row))
    buffer = len(doc['buffers'])
    view = len(doc['bufferViews'])
    index = len(doc['accessors'])
    doc['buffers'].append({'byteLength': len(payload),
                           'uri': 'data:application/octet-stream;base64,' + base64.b64encode(payload).decode()})
    doc['bufferViews'].append({'buffer': buffer, 'byteLength': len(payload)})
    doc['accessors'].append({'bufferView': view, 'componentType': 5126, 'count': len(rotations), 'type': 'VEC4'})
    return index


def key_angle(bone, clip, key):
    _, amplitudes, offset = MOTION[bone]
    return math.radians(amplitudes[clip]) * math.sin(2 * math.pi * (key / 30 + offset))


def quaternion(axis, angle):
    return tuple(math.sin(angle / 2) if i == axis else 0.0 for i in range(3)) + (math.cos(angle / 2),)


def prepare(output, neutral_head):
    create(output)
    shutil.copyfile(SOURCE / 'third_person/CHARACTER-LICENSE.txt', output / 'CHARACTER-LICENSE.txt')
    assets = output / 'assets'
    mesh = assets / 'hero.gltf'
    if tuple(add_fast_clip(mesh)) != DURATIONS:
        raise ValueError('Unexpected duration in the public locomotion source')
    doc = json.loads(mesh.read_bytes())
    nodes = doc['nodes']
    indices = {node['name']: index for index, node in enumerate(nodes)}
    hips, spine, head = (indices[name] for name in ('hips', 'spine', 'head'))
    if head not in nodes[spine]['children'] or nodes[head]['translation'] != [0, .43, 0]:
        raise ValueError('Unexpected public skeleton layout')
    root, neck = len(nodes), len(nodes) + 1
    nodes.append({'name': 'root', 'children': [hips]})
    nodes.append({'name': 'neck', 'translation': [0, .27, 0], 'children': [head]})
    nodes[head]['translation'] = [0, .16, 0]
    nodes[spine]['children'] = [neck if child == head else child for child in nodes[spine]['children']]
    roots = doc['scenes'][doc['scene']]['nodes']
    roots[roots.index(hips)] = root
    doc['skins'][0]['skeleton'] = root
    indices.update(root=root, neck=neck)
    for clip, animation in enumerate(doc['animations']):
        time = animation['samplers'][0]['input']
        if doc['accessors'][time]['count'] != 31:
            raise ValueError('Expected a uniform 31-key source')
        for bone, (axis, _, _) in MOTION.items():
            if neutral_head and bone in ('neck', 'head'):
                continue
            output_index = append_quaternions(doc, [quaternion(axis, key_angle(bone, clip, k)) for k in range(31)])
            index = len(animation['samplers'])
            animation['samplers'].append({'input': time, 'output': output_index, 'interpolation': 'LINEAR'})
            animation['channels'].append({'sampler': index, 'target': {'node': indices[bone], 'path': 'rotation'}})
    doc['asset']['extras']['motionFixture'] = 'AzureRender original CC0 head and torso motion fixture'
    save_json(mesh, doc)
    graph = json.loads((assets / 'locomotion.json').read_bytes())
    graph['states'].append({'name': 'run', 'clip': 2})
    graph.update(schemaVersion=2, locomotion={'schemaVersion': 1, 'smoothingSeconds': .12,
        'maximumCyclesPerSecond': 6, 'samples': [
            {'clip': i, 'speed': speed, 'duration': DURATIONS[i]} for i, speed in enumerate((0, 2, 5))]})
    save_json(assets / 'locomotion.json', graph)
    path = assets / 'courtyard.azurelevel'
    scene = json.loads(path.read_bytes())
    scene['nodes'] = [node for node in scene['nodes'] if node['id'] in ('hero', 'ground', 'camera')]
    for node in scene['nodes']:
        if node['id'] == 'ground':
            node['components']['azure.transform']['data'].update(translation=[0, -.25, 0], scale=[20, .25, 20])
        if node['id'] == 'camera':
            node['components']['azure.third-person-camera']['data'].update(distance=3.6, targetHeight=1.03)
    save_json(path, scene)
    return {bone: indices[bone] for bone in MOTION}


def expected_rotation(bone, samples):
    terms = []
    for sample in samples:
        axis, _, _ = MOTION[bone]
        clip = sample['clip']
        key = sample['time'] % DURATIONS[clip] / DURATIONS[clip] * 30
        left = int(key)
        fraction = key - left
        # Each individual clip rotates about a fixed axis, so slerp interpolates its angle.
        angle = (1 - fraction) * key_angle(bone, clip, left) + fraction * key_angle(bone, clip, left + 1)
        terms.append((sample['weight'], quaternion(axis, angle)))
    # The fixture keeps every quaternion in the same hemisphere.
    mixed = [sum(weight * q[i] for weight, q in terms) for i in range(4)]
    norm = math.sqrt(sum(value * value for value in mixed))
    return [value / norm for value in mixed]


def verify(output, neutral_head):
    report = json.loads((output / 'runtime.json').read_bytes())
    if report['presentationErrors'] or report['scriptErrors']:
        raise ValueError('Player presentation or script errors')
    poses = [json.loads(line)['nodes']['hero'] for line in
             (output / 'pose-frames.jsonl').read_text(encoding='utf-8').splitlines()]
    route_rows = [row for row in report['routeFrames'] if row['animations']]
    route = [next(item for item in row['animations'] if item['node'] == 'hero') for row in route_rows]
    character = [next(item for item in row['characters'] if item['node'] == 'hero') for row in route_rows]
    if len(route) != len(poses):
        raise ValueError(f'Runtime and raster frame counts differ: {len(route)}, {len(poses)}')
    errors = dict.fromkeys(MOTION, 0.0)
    neutral_errors = dict.fromkeys(('neck', 'head'), 0.0)
    dominant = set()
    three_way = 0
    for state, pose in zip(route, poses, strict=True):
        if pose['animation']['clip'] != state['clip'] or abs(pose['animation']['seconds'] - state['time']) > 1e-8:
            raise ValueError('Runtime and raster frame clip or time differ')
        samples = state['samples']
        if not samples or abs(sum(x['weight'] for x in samples) - 1) > 1e-5:
            raise ValueError('Expected normalized locomotion samples')
        dominant.add(state['clip'])
        three_way += sum(x['weight'] > .005 for x in samples) == 3
        for joint in pose['joints']:
            bone = joint['name']
            expected = expected_rotation(bone, samples)
            errors[bone] = max(errors[bone], math.dist(expected, joint['localRotation']))
            if bone in neutral_errors:
                neutral_errors[bone] = max(neutral_errors[bone], math.dist((0, 0, 0, 1), joint['localRotation']))
    settled = next(x['weight'] for x in route[-1]['samples'] if x['clip'] == 0)
    yaw_sweep = sum(abs(math.remainder(a['rotation'][1] - b['rotation'][1], 360))
                    for a, b in zip(character, character[1:]))
    travel = math.dist(character[0]['position'], character[-1]['position'])
    result = {'frames': len(route), 'dominantClips': sorted(dominant), 'threeWayFrames': three_way,
              'finalIdleWeight': settled, 'rotationErrors': errors, 'neutralHeadErrors': neutral_errors,
              'actorYawTravelDegrees': yaw_sweep, 'actorDisplacementMeters': travel,
              'replayedActions': report['replayedActions']}
    save_json(output / 'metrics.json', result)
    if dominant != {0, 1, 2} or not three_way or settled < .99 or yaw_sweep < 45 or travel < 2:
        raise ValueError('Route must exercise idle, walk, run, three-way blend, turning and settle')
    if neutral_head:
        if any(errors[bone] < .06 or neutral_errors[bone] > 2e-5 for bone in neutral_errors):
            raise ValueError('Control must reproduce visibly missing neck and head articulation')
    elif max(errors.values()) > 2e-5:
        raise ValueError(f'Raster bones diverge from shared mix: {errors}')
    return result


def render(player, output, project, joints, fps, duration=3.6, width=480, height=270):
    count = round(fps * duration)
    actions = [{'frame': 0, 'action': 'focus', 'focused': True}]
    actions.extend({'frame': round(t * fps), 'action': 'key', 'key': key, 'down': down} for t, key, down in ROUTE)
    save_json(output / 'input.json', {'schemaVersion': 1, 'actions': actions})
    trace = output / 'trace.json'
    save_json(trace, {'frameLimit': count, 'nodes': [{'id': 'hero', 'joints': list(joints.values())}]})
    command = [str(player), '--headless', '--project', str(project / 'project.azureproject'),
               '--width', str(width), '--height', str(height), '--capture-dir', str(output / 'frames'),
               '--capture-frames', str(count), '--capture-fps', str(fps), '--fixed-frame-step',
               '--game-actions', str(output / 'input.json'), '--runtime-report', str(output / 'runtime.json'),
               '--save-root', str(output / 'save')]
    save_json(output / 'command.json', {'arguments': command, 'poseTrace': str(trace),
              'playerSha256': hashlib.sha256(player.read_bytes()).hexdigest()})
    with (output / 'player.log').open('w', encoding='utf-8') as log:
        subprocess.run(command, env={**os.environ, 'AZURE_RENDER_POSE_TRACE': str(trace),
                                     'AZURERENDER_EDITOR_CONFIG': str(output / 'settings')},
                       stdout=log, stderr=subprocess.STDOUT, check=True, timeout=95)
    log = (output / 'player.log').read_text(encoding='utf-8', errors='replace')
    if re.search(r'VUID-|Validation Error|\[error\]', log) or 'Allocator after unload: buffers=0 images=0' not in log:
        raise ValueError('Expected clean rendering and resource unload')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--player', type=Path)
    parser.add_argument('--fps', type=int, choices=(30, 60), default=30)
    parser.add_argument('--neutral-head', action='store_true')
    parser.add_argument('--vulkan-cache', type=Path, help='Copy a compatible candidate cache into the new project')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    project = output / 'project'
    joints = prepare(project, args.neutral_head)
    if args.vulkan_cache and args.vulkan_cache.is_dir():
        shutil.copytree(args.vulkan_cache, project / '.azure/cache/vulkan')
    if args.player:
        render(args.player.resolve(), output, project, joints, args.fps)
        print(json.dumps(verify(output, args.neutral_head)))


if __name__ == '__main__':
    main()
