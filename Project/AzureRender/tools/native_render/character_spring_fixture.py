"""Build the original AzureRender skirt rig and its deterministic review route."""

import argparse
import base64
import copy
import json
from pathlib import Path
import struct

from character_motion_fixture import prepare, save_json


FRAMES_PER_SECOND = 30
DURATION_SECONDS = 23


def append_accessor(doc, rows, width, component=5126, kind=None):
    values = [value for row in rows for value in row]
    value_format = {5126: 'f', 5123: 'H'}[component]
    payload = struct.pack(f'<{len(values)}{value_format}', *values)
    buffer = len(doc['buffers'])
    view = len(doc['bufferViews'])
    index = len(doc['accessors'])
    doc['buffers'].append({'byteLength': len(payload),
                           'uri': 'data:application/octet-stream;base64,' + base64.b64encode(payload).decode()})
    doc['bufferViews'].append({'buffer': buffer, 'byteLength': len(payload)})
    row = {'bufferView': view, 'componentType': component, 'count': len(rows),
           'type': kind or ('SCALAR' if width == 1 else f'VEC{width}')}
    if width == 3 and component == 5126:
        row.update(min=[min(v[i] for v in rows) for i in range(width)],
                   max=[max(v[i] for v in rows) for i in range(width)])
    doc['accessors'].append(row)
    return index


def read_bind_matrices(doc, accessor_index):
    accessor = doc['accessors'][accessor_index]
    view = doc['bufferViews'][accessor['bufferView']]
    data = base64.b64decode(doc['buffers'][view['buffer']]['uri'].split(',', 1)[1])
    start = view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
    return [struct.unpack_from('<16f', data, start + i * view.get('byteStride', 64))
            for i in range(accessor['count'])]


def add_panel(doc, sign, x, skin_slots, material):
    rows = [(0, .090, 0), (.45, .092, .45), (1, .102, 1), (1.5, .099, .52), (2, .102, 1)]
    positions, normals, uvs, joints, weights, indices = [], [], [], [], [], []
    for y, width, fraction in rows:
        for side in (-1, 1):
            positions.append((x + width * side, .90 - .165 * y, sign * (.22 + .016 * y)))
            normals.append((0, .02, sign))
            uvs.append(((side + 1) / 2, y / 2))
            joint = min(int(y), 1)
            joints.append((skin_slots[joint], skin_slots[joint+1], 0, 0))
            blend = 0 if y == 1 else fraction
            weights.append((1 - blend, blend, 0, 0))
    for row in range(len(rows)-1):
        a = row*2
        faces = ((a,a+2,a+1),(a+1,a+2,a+3))
        indices.extend((node,) for tri in faces for node in (tri if sign > 0 else tri[::-1]))
    primitive = {'attributes': {
        'POSITION': append_accessor(doc, positions, 3), 'NORMAL': append_accessor(doc, normals, 3),
        'TEXCOORD_0': append_accessor(doc, uvs, 2), 'JOINTS_0': append_accessor(doc, joints, 4, 5123),
        'WEIGHTS_0': append_accessor(doc, weights, 4)},
        'indices': append_accessor(doc, indices, 1, 5123), 'material': material,
        'targets': [{'POSITION': append_accessor(doc, [(0,0,0)]*len(positions), 3)}]}
    doc['meshes'][0]['primitives'].append(primitive)


def add_visor(doc, skin_slot, material):
    positions = [(-.113,1.64,-.143), (-.113,1.73,-.143), (.113,1.64,-.143), (.113,1.73,-.143)]
    doc['meshes'][0]['primitives'].append({'attributes': {
        'POSITION': append_accessor(doc, positions, 3), 'NORMAL': append_accessor(doc, [(0,0,-1)]*4, 3),
        'TEXCOORD_0': append_accessor(doc, [(0,0),(0,1),(1,0),(1,1)], 2),
        'JOINTS_0': append_accessor(doc, [(skin_slot,0,0,0)]*4, 4, 5123),
        'WEIGHTS_0': append_accessor(doc, [(1,0,0,0)]*4, 4)},
        'indices': append_accessor(doc, [(0,),(1,),(2,),(2,),(1,),(3,)], 1, 5123),
        'material': material, 'targets': [{'POSITION': append_accessor(doc, [(0,0,0)]*4, 3)}]})


def add_waist_band(doc, skin_slot, material):
    positions, normals, uvs, indices = [], [], [], []
    upper = ((-.23,1.0,-.125),(.23,1.0,-.125),(.23,1.0,.125),(-.23,1.0,.125))
    lower = ((-.245,.894,-.225),(.245,.894,-.225),(.245,.894,.225),(-.245,.894,.225))
    for face, normal in enumerate(((0,.50,-.87),(.99,.14,0),(0,.50,.87),(-.99,.14,0))):
        next_corner = (face+1)%4
        base = len(positions)
        positions.extend((upper[face], upper[next_corner], lower[face], lower[next_corner]))
        normals.extend((normal,)*4)
        uvs.extend(((0,1),(1,1),(0,0),(1,0)))
        indices.extend((base+i,) for i in (0,1,2,2,1,3))
    count = len(positions)
    doc['meshes'][0]['primitives'].append({'attributes': {
        'POSITION': append_accessor(doc, positions, 3), 'NORMAL': append_accessor(doc, normals, 3),
        'TEXCOORD_0': append_accessor(doc, uvs, 2),
        'JOINTS_0': append_accessor(doc, [(skin_slot,0,0,0)]*count, 4, 5123),
        'WEIGHTS_0': append_accessor(doc, [(1,0,0,0)]*count, 4)},
        'indices': append_accessor(doc, indices, 1, 5123), 'material': material,
        'targets': [{'POSITION': append_accessor(doc, [(0,0,0)]*count, 3)}]})

def bind_skirt(mesh):
    doc = json.loads(mesh.read_bytes())
    nodes = doc['nodes']
    named = {node['name']: i for i, node in enumerate(nodes)}
    skin = doc['skins'][0]
    matrices = read_bind_matrices(doc, skin['inverseBindMatrices'])
    colors = [(0.025,.4,.44,1), (.025,.17,.31,1), (.025,.065,.075,1)]
    material = len(doc['materials'])
    for color in colors:
        doc['materials'].append({'name': 'original-test-color', 'doubleSided': True,
            'pbrMetallicRoughness': {'baseColorFactor': color, 'roughnessFactor': .64, 'metallicFactor': .04}})
    add_visor(doc, skin['joints'].index(named['head']), material+2)
    chains = []
    traced = {}
    for z in (1,-1):
        for side in (-1,1):
            name = f'hem-{len(chains)+1}'
            parent = named['hips']
            slots, paths = [], []
            x = .125 * side
            for i, local in enumerate(((x,0,z*.22),(0,-.165,z*.016),(0,-.165,z*.016))):
                label = f'{name}-{i+1}'
                index = len(nodes)
                position = (x,.9-i*.165,z*(.22+i*.016))
                nodes[parent].setdefault('children', []).append(index)
                nodes.append({'name': label, 'translation': local})
                parent = index
                slots.append(len(skin['joints']))
                paths.append('root/hips/' + '/'.join(f'{name}-{j+1}' for j in range(i+1)))
                skin['joints'].append(index)
                matrices.append([1,0,0,0,0,1,0,0,0,0,1,0,*[-a for a in position],1])
                traced[label] = index
            add_panel(doc, z, x, slots, material+(side > 0))
            chains.append({'id':name,'bones':paths,'stiffness':175,'damping':9,'inertia':.32,
                           'radius':.085,'gravity':[0,-3,0]})
    add_waist_band(doc, skin['joints'].index(named['hips']), material+2)
    skin['inverseBindMatrices'] = append_accessor(doc, matrices, 16, kind='MAT4')
    save_json(mesh, doc)
    capsules = [
        {'bone':'root/hips','start':[0,-.05,0],'end':[0,.32,0],'radius':.15},
        {'bone':'root/hips/left-thigh','start':[0,0,0],'end':[0,-.35,0],'radius':.091},
        {'bone':'root/hips/right-thigh','start':[0,0,0],'end':[0,-.35,0],'radius':.091}]
    return {'schemaVersion':1,'chains':chains,'colliders':capsules,'resetDistance':.75}, traced


def make_scene(output, enabled):
    joints = prepare(output, False)
    assets = output / 'assets'
    config, hem_joints = bind_skirt(assets / 'hero.gltf')
    path = assets / 'locomotion.json'
    graph = json.loads(path.read_bytes())
    if enabled:
        graph['springBones'] = config
    save_json(path, graph)
    path = assets / 'courtyard.azurelevel'
    scene = json.loads(path.read_bytes())
    for node in scene['nodes']:
        if node['id'] == 'camera':
            node['components']['azure.third-person-camera']['data'].update(
                distance=3.35, sensitivity=.20, targetHeight=.86, shoulder=.1)
    pavement = json.loads((assets/'cube.gltf').read_bytes())
    pavement['materials'][0]['pbrMetallicRoughness']['baseColorFactor'] = [.10,.29,.35,1]
    save_json(assets/'lane-mark.gltf', pavement)
    scene['resources'].append({'id':'lane-mark','asset':'assets:/lane-mark.gltf'})
    saved = []
    ground = next(node for node in scene['nodes'] if node['id'] == 'ground')
    for i in range(9):
        marker = copy.deepcopy(ground)
        marker.update(id=f'track-{i}', name=f'Track marker {i}', resourceId='lane-mark')
        marker['components'].pop('azure.rigid-body')
        marker['components']['azure.transform']['data'].update(
            translation=[-1.3,.018,-i*.8+1],scale=[.055,.018,.16])
        saved.append(marker)
    scene['nodes'].extend(saved)
    save_json(path, scene)
    return {**joints, **hem_joints}


def actions(fps):
    events = [{'frame': 0, 'action': 'focus', 'focused': True}]
    # A continuous player camera orbit reads the back, side and front of the original mesh.
    for start, end, degrees in ((2,4,90),(6,8,90),(10,13,180)):
        steps = round((end-start)*fps)
        events += [{'frame': round(start*fps)+step, 'action':'camera', 'x':degrees/(.2*steps)}
                   for step in range(steps)]
    for time, key, down in ((14,87,True),(16,340,True),(18,340,False),(18,87,False),
                            (18.55,68,True),(19.25,68,False),(20.3,83,True),(20.9,83,False)):
        events.append({'frame': round(time*fps), 'action':'key', 'key':key, 'down':down})
    return {'schemaVersion':1,'actions':sorted(events,key=lambda event:event['frame'])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--no-dynamics', action='store_true')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    joints = make_scene(output/'project', not args.no_dynamics)
    save_json(output/'input.json', actions(FRAMES_PER_SECOND))
    save_json(output/'joints.json', joints)


if __name__ == '__main__':
    main()
