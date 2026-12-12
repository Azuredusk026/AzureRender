"""Bake the arm swing, then fit airborne and landing keys to the workshop floor."""
import argparse
import hashlib
import json
import math
import subprocess
import sys
from pathlib import Path

import numpy as np

PROJECT = Path(__file__).resolve().parent
sys.path.insert(0, str(PROJECT.parents[1] / 'tools' / 'humanoid_showcase'))
from geometry import Source
sys.path.insert(0, str(PROJECT.parents[1] / 'tools' / 'animation_continuity'))
from fit_landing import fit_bytes

SOURCE = '2a62429e463274fe3591f832dd0dd46a0f34f0f2:Project/AzureRender/projects/Core3CShowcase/assets/courier.glb'
SHA256 = 'ef1fecf5573f66d780f72035f3f9af136f3254edd3058fdfce5718b74a231968'
ARMS = {joint + '_' + side for side in 'lr' for joint in ('clavicle', 'upperarm', 'lowerarm', 'hand')}


def mix(a, b, weight):
    """Normalized interpolation on the short arc of the quaternion sphere."""
    if np.dot(a, b) < 0:
        b = -b
    q = (1 - weight) * a + weight * b
    return q / np.linalg.norm(q)


def smooth(t):
    t = max(0, min(1, t))
    return t * t * (3 - 2 * t)


def action(clip, phase):
    # Sample the running stride where the left knee and right hand lead.
    # Leave the preparatory crouch intact and relax both elbows during landing.
    if clip == 'jump-start':
        t = smooth((phase - .22) / .78)
        return .87 * t, .68 + .25 * t
    if clip == 'jump-air':
        return .87, .93 - .18 * math.sin(math.pi * phase) ** 2
    t = smooth(phase)
    return .87 * (1 - t), .93 - .23 * t


def bake(content):
    if hashlib.sha256(content).hexdigest() != SHA256:
        raise ValueError('Expected the original solid-sole courier GLB')
    source = Source(content)
    doc = source.g
    output = bytearray(content)
    binary = len(content) - len(source.buffers[0])

    def tracks(clip):
        animation = next(a for a in doc['animations'] if a['name'] == clip)
        result = {}
        for channel in animation['channels']:
            target = channel['target']
            name = doc['nodes'][target['node']]['name']
            if target['path'] == 'rotation' and name in ARMS:
                result[name] = animation['samplers'][channel['sampler']]['output']
        if result.keys() != ARMS:
            raise ValueError(f'Incomplete arm tracks in {clip}')
        return result

    run = tracks('run')
    for clip in ('jump-start', 'jump-air', 'jump-land'):
        for bone, index in tracks(clip).items():
            keys = source.array(index).astype(float)
            stride = source.array(run[bone]).astype(float)
            for i, key in enumerate(keys):
                weight, phase = action(clip, i / (len(keys) - 1))
                frame = phase * (len(stride) - 1)
                j = int(frame)
                arm = mix(stride[j], stride[j + 1], frame - j)
                keys[i] = mix(key, arm, weight)
                if i and np.dot(keys[i - 1], keys[i]) < 0:
                    keys[i] *= -1
            view = doc['bufferViews'][doc['accessors'][index]['bufferView']]
            dst = binary + view['byteOffset']
            data = keys.astype('<f4').tobytes()
            if len(data) != view['byteLength'] or not np.isfinite(keys).all():
                raise ValueError(f'Invalid rotation data for {bone}')
            output[dst:dst + len(data)] = data
    return bytes(output)


def calibrate(content):
    rig = json.loads((PROJECT / 'rig.json').read_bytes())
    return fit_bytes(content, rig, .0145)[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, help='Original solid/assets/courier.glb')
    parser.add_argument('--output', type=Path, help='Write a new GLB instead of checking the project GLB')
    args = parser.parse_args()
    content = (args.source.read_bytes() if args.source else
               subprocess.check_output(['git', 'show', SOURCE], cwd=PROJECT))
    result = calibrate(bake(content))
    if args.output:
        with args.output.open('xb') as dest:
            dest.write(result)
    elif result != (PROJECT / 'assets' / 'courier.glb').read_bytes():
        raise ValueError('Project jump animation differs from the recipe')
    print(hashlib.sha256(result).hexdigest())


if __name__ == '__main__':
    main()
