"""Bake KayKit's independently rigged CC0 Mage for the 3C workshop."""
import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import sys
from urllib.request import urlopen

import numpy as np

PROJECT = Path(__file__).resolve().parent
TOOLS = PROJECT.parents[1] / 'tools'
sys.path.insert(0, str(TOOLS))
from humanoid_contract import bind_humanoid, parents_from_children
from humanoid_showcase.geometry import Model, Source

REPO = 'KayKit-Game-Assets/KayKit-Character-Pack-Adventures-1.0'
REV = '672074b73ba276876a19e8816ecdc5241817ab47'
BASE = f'https://raw.githubusercontent.com/{REPO}/{REV}/'
URL = BASE + 'addons/kaykit_character_pack_adventures/Characters/gltf/Mage.glb'
HASH = 'cf898585da33fab50c724d31605fb931eb2912e6d2280092141e98ca81ad507d'
SCALE = .72
CLIPS = ['Idle', 'Walking_A', 'Running_A', 'Jump_Start', 'Jump_Idle', 'Jump_Land',
         'Walking_A', 'Walking_A']


def turn_track(idle, node, path, times, values):
    # Enter and leave at the idle pose. The script owns world yaw throughout.
    t = np.linspace(0, 1, 51)
    rest = idle[node, path]
    keys = values.copy()
    if path == 'rotation':
        keys[np.sum(keys*rest, axis=1) < 0] *= -1
    stride = np.column_stack([np.interp(t*times[-1, 0], times[:, 0], v) for v in keys.T])
    a = np.clip(np.minimum(t, 1-t)*6, 0, 1)
    out = rest + (stride-rest)*(a*a*(3-2*a))[:, None]
    if path == 'rotation':
        out /= np.linalg.norm(out, axis=1, keepdims=True)
    return t*1.67, out


def build_rig(source):
    model = Model()
    g, doc = source.g, model.g
    doc['asset']['generator'] = 'AzureRender KayKit avatar adapter 1'
    model.texture('mage_texture', source.raw(g['images'][0]['bufferView']))
    doc['materials'] = deepcopy(g['materials'])
    # Keep the native joint hierarchy, hat and cape. Drop optional hand props.
    keep = [i for i, n in enumerate(g['nodes']) if i not in (0, 1, 7, 8)]
    index = {old: new for new, old in enumerate(keep)}
    for i in keep:
        node = deepcopy(g['nodes'][i])
        children = [index[j] for j in node.pop('children', []) if j in index]
        if children:
            node['children'] = children
        if 'translation' in node:
            node['translation'] = (np.array(node['translation'])*SCALE).tolist()
        if 'mesh' in node:
            part = g['meshes'][node['mesh']]['primitives'][0]
            attrs = {k: source.array(v) for k, v in part['attributes'].items()}
            attrs['POSITION'] = attrs['POSITION']*SCALE
            if node['name'] == 'Mage_Cape':
                attrs['POSITION'][:, 1] *= .73
            node['mesh'] = model.mesh(node['name'], attrs, source.array(part['indices']), 0)
        model.add('nodes', node)
    doc['scenes'][0]['nodes'] = [index[i] for i in g['scenes'][0]['nodes']]
    # glTF evaluates skinned mesh instances in scene space. Preserve joint paths
    # while separating the six instances from the identity Rig node.
    rig = next(node for node in doc['nodes'] if node['name'] == 'Rig')
    if set(rig) != {'name', 'children'}:
        raise ValueError('Expected the identity Rig container')
    instances = [i for i in rig['children'] if 'skin' in doc['nodes'][i]]
    rig['children'] = [i for i in rig['children'] if i not in instances]
    doc['scenes'][0]['nodes'].extend(instances)
    bind = source.inverse_bind().copy()
    bind[:, :3, 3] *= SCALE
    doc['skins'] = [dict(name='Rig', joints=[index[i] for i in g['skins'][0]['joints']],
                         inverseBindMatrices=model.array(bind.transpose(0, 2, 1).reshape(-1, 16)))]
    doc['animations'] = []
    idle = {}
    for slot, name in enumerate(CLIPS):
        clip = deepcopy(next(a for a in g['animations'] if a['name'] == name))
        if slot >= 6:
            clip['name'] = 'TurnLeft' if slot == 6 else 'TurnRight'
        for channel in clip['channels']:
            target = channel['target']
            node = g['nodes'][target['node']]['name']
            target['node'] = index[target['node']]
            sampler = clip['samplers'][channel['sampler']]
            times = source.array(sampler['input'])
            values = source.array(sampler['output'])
            if target['path'] == 'translation':
                values = values*SCALE
            if slot == 0:
                idle[node, target['path']] = values[0]
            path = target['path']
            if slot in (3, 4, 5) and path == 'rotation' and node.startswith(('upperarm.', 'lowerarm.')):
                # Pull the raised arms toward the model's own relaxed carrying pose.
                neutral = idle[node, path]
                keys = np.where((values @ neutral < 0)[:, None], -values, values)
                values = .48*keys + .52*neutral
                values /= np.linalg.norm(values, axis=1, keepdims=True)
            if slot >= 6:
                times, values = turn_track(idle, node, path, times, values)
            sampler.update(input=model.array(times, bounds=True), output=model.array(values))
        doc['animations'].append(clip)
    return model, bind


def contract(nodes):
    parents = parents_from_children(nodes)
    def path(i):
        name = nodes[i]['name']
        return name if parents[i] < 0 else path(parents[i])+'/'+name
    paths = {n['name']: path(i) for i, n in enumerate(nodes)}
    bones = {key: paths[key] for key in ('hips', 'spine', 'chest', 'head')}
    for side, suffix in [('left', '.l'), ('right', '.r')]:
        for label in ('UpperArm', 'LowerArm', 'Hand', 'UpperLeg', 'LowerLeg', 'Foot', 'Toes'):
            bones[side+label] = paths[label.lower()+suffix]
    rig = dict(schemaVersion=1, bones=bones)
    bind_humanoid(nodes, parents, rig)
    return rig


def motion(bind):
    graph = json.loads((PROJECT/'assets/locomotion.json').read_bytes())
    del graph['springBones']
    graph['inertialization'] = {'schemaVersion': 1}
    for state in graph['states']:
        for sample in state.get('blendSpace', {}).get('samples', []):
            sample['duration'] = (32/30, 32/30, .8)[sample['clip']]
    feet = graph['footPlant']
    for leg, suffix, index in zip(feet['legs'], ['.l', '.r'], [17, 21]):
        def point(z):
            x = np.linalg.inv(bind[index])[0, 3]
            return (bind[index] @ [x, 0, z*SCALE, 1])[:3].tolist()
        leg.update(joints=[j+suffix for j in ('upperleg', 'lowerleg', 'foot')],
                   toe='toes'+suffix, sole=point(.045), heel=point(-.085))
    return graph


def build(work):
    work.mkdir(parents=True, exist_ok=True)
    source = work/'Mage.glb'
    data = source.read_bytes() if source.exists() else urlopen(URL, timeout=50).read(4 << 20)
    if hashlib.sha256(data).hexdigest() != HASH:
        raise ValueError('Unexpected KayKit source fingerprint')
    model, bind = build_rig(Source(data))
    model.save(work/'apprentice.glb')
    graph = motion(bind)
    (work/'apprentice.json').write_bytes((json.dumps(graph, indent=2)+'\n').encode())
    record = dict(generator='build_mage.py', revision=1, author='Kay Lousberg',
                  license='CC0-1.0', licenseUrl=BASE+'LICENSE.txt', source=URL, sourceSha256=HASH,
                  collection='https://kaylousberg.itch.io/kaykit-adventurers',
                  joints=len(model.g['skins'][0]['joints']), rig=contract(model.g['nodes']),
                  scale=SCALE, inputClips=CLIPS,
                  turn='Walking_A retimed to 1.67 s with idle endpoints, world yaw driven by apprentice.lua',
                  adaptation='Shortened cape, relaxed jump arms using Idle, optional props excluded',
                  sha256={p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                          for p in [work/'apprentice.glb', work/'apprentice.json']})
    (work/'KAYKIT-SOURCES.json').write_bytes((json.dumps(record, indent=2)+'\n').encode())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('work', type=Path)
    build(parser.parse_args().work)
