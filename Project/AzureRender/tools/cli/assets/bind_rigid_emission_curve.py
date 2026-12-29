"""Bind a linear RGB emission clip to a rigid, opaque glTF material slot.

The emission image supplies RGB radiance and alpha coverage. The base material
keeps its lighting; three additive child nodes share the original geometry.
"""
import argparse
import base64
import copy
import json
import os
from pathlib import Path
import struct
import tempfile

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

from .convert_material_semantics import read_asset, slots, write_asset


OPACITY = 'AZURE_node_opacity'


def positive_float(value):
    if type(value) not in (int, float) or not 0 <= value <= 3.4028234e38:
        raise ValueError('Time and radiance must be finite nonnegative float32 numbers')
    return struct.unpack('<f', struct.pack('<f', value))[0]


def unpack_keys(keys):
    if not isinstance(keys, list) or len(keys) < 2:
        raise ValueError('Provide at least two emission keys')
    times, colors = [], []
    for key in keys:
        if (not isinstance(key, list) or len(key) != 2 or not isinstance(key[1], list)
                or len(key[1]) != 3):
            raise ValueError('Expected [seconds, [red, green, blue]]')
        time = positive_float(key[0])
        if (not times and time != 0) or (times and time <= times[-1]):
            raise ValueError('Times must increase from zero at float32 precision')
        times.append(time)
        colors.append([positive_float(v) for v in key[1]])
    return times, list(zip(*colors))


def additive_material(name, texture, axis, scale, double_sided):
    tint = [0, 0, 0, 1]
    tint[axis] = scale
    layer = dict(role='base', texture=texture, sampleMode='rgba',
                 uv=dict(set=0, scaleOffset=[1,1,0,0], rotation=[1,0,0,1], speed=[0,0]))
    surface = dict(schemaVersion=2, lighting='unlit', layers=[layer], tint=tint,
                   blendTint=[0,0,0,0], clock=dict(rate=1,offsetSeconds=0),
                   softIntersection=dict(enabled=False,distance=1,bias=0),
                   highlightExpansion=dict(threshold=1,gain=0), postExposureWeight=0,
                   globalColorWeight=0, depthCompare='less-or-equal', composite='additive', submission='opaque-overlay')
    profile = {'schemaVersion': 2, 'class': 'generic',
               'features': ['unlit-surface','unlit-texture-layers'], 'surface': surface}
    return dict(name=name, alphaMode='BLEND', doubleSided=double_sided,
                extras=dict(azureSlotId=name, azureRenderMaterial=profile))


def append_accessors(model, columns):
    blob = bytearray()
    accessors = model.setdefault('accessors', [])
    views = model.setdefault('bufferViews', [])
    buffers = model.setdefault('buffers', [])
    indices = []
    for column in columns:
        packed = struct.pack('<'+'f'*len(column), *column)
        indices.append(len(accessors))
        accessors.append(dict(bufferView=len(views), componentType=5126, count=len(column),
                              type='SCALAR', min=[min(column)], max=[max(column)]))
        views.append(dict(buffer=len(buffers), byteOffset=len(blob), byteLength=len(packed)))
        blob.extend(packed)
    uri = 'data:application/octet-stream;base64,' + base64.b64encode(blob).decode('ascii')
    buffers.append(dict(byteLength=len(blob),uri=uri))
    return indices


def bind_curve(document, config):
    if (not isinstance(config, dict) or set(config) != {'schemaVersion','slot','clip','keys'}
            or type(config['schemaVersion']) is not int or config['schemaVersion'] != 1
            or not isinstance(config['clip'], str) or not config['clip'].strip()):
        raise ValueError('Invalid emission curve configuration')
    times, columns = unpack_keys(config['keys'])
    out = copy.deepcopy(document)
    identities = slots(out)
    if config['slot'] not in identities:
        raise ValueError('Unknown emission source slot')
    source_index = identities.index(config['slot'])
    material = out['materials'][source_index]
    binding = material.get('emissiveTexture', {})
    if (material.get('alphaMode','OPAQUE') != 'OPAQUE' or binding.get('texCoord',0) != 0
            or set(binding) - {'texCoord','index'} or type(binding.get('index')) is not int
            or not 0 <= binding['index'] < len(out.get('textures', []))):
        raise ValueError('A rigid opaque base with a UV0 emission texture is required')
    texture = material.pop('emissiveTexture')['index']
    material['emissiveFactor'] = [0,0,0]
    used = out.setdefault('extensionsUsed', [])
    if OPACITY not in used:
        used.append(OPACITY)
    clips = out.setdefault('animations', [])
    matches = [c for c in clips if c.get('name') == config['clip']]
    if len(matches) > 1:
        raise ValueError('Ambiguous clip name')
    if matches:
        clip = matches[0]
    else:
        clip = dict(name=config['clip'],channels=[],samplers=[])
        clips.append(clip)
    ext = clip.setdefault('extensions', {}).setdefault(OPACITY,dict(schemaVersion=1,channels=[]))
    if ext.get('schemaVersion') != 1:
        raise ValueError('Unsupported node opacity animation')
    gains = [max(1., max(column)) for column in columns]
    normalized = [[v/gain for v in column] for column,gain in zip(columns,gains)]
    time, *values = append_accessors(out, [times, *normalized])
    samplers, materials = [], []
    for axis in range(3):
        samplers.append(len(clip['samplers']))
        clip['samplers'].append(dict(input=time,output=values[axis],interpolation='LINEAR'))
        name = config['slot'] + '/emission-' + 'rgb'[axis]
        if name in identities:
            raise ValueError('Generated emission slot already exists')
        materials.append(len(out['materials']))
        out['materials'].append(additive_material(name,texture,axis,gains[axis],material.get('doubleSided',False)))
    overlay_meshes = {}
    for mesh_id, mesh in enumerate(list(out['meshes'])):
        primitives = [p for p in mesh['primitives'] if p.get('material') == source_index]
        if not primitives:
            continue
        if any(p.get('mode',4) != 4 or 'TEXCOORD_0' not in p['attributes'] or p.get('targets')
               for p in primitives):
            raise ValueError('Emission layers require rigid UV0 triangles')
        overlay_meshes[mesh_id] = []
        for new_material in materials:
            overlay_meshes[mesh_id].append(len(out['meshes']))
            out['meshes'].append(dict(primitives=[dict(copy.deepcopy(p),material=new_material)
                                                  for p in primitives]))
    if slots(out)[:len(identities)] != identities:
        raise ValueError('Generated names would change existing slot identities')
    opacity_targets = {channel['node'] for existing in clips
                       for channel in existing.get('extensions',{}).get(OPACITY,{}).get('channels',[])}
    bound = 0
    for index,parent in enumerate(list(out['nodes'])):
        if parent.get('mesh') not in overlay_meshes:
            continue
        if ('skin' in parent or 'weights' in parent or index in opacity_targets
                or OPACITY in parent.get('extensions',{})):
            raise ValueError('Emission child requires a rigid mesh node')
        for axis, mesh_id in enumerate(overlay_meshes[parent['mesh']]):
            child = len(out['nodes'])
            parent.setdefault('children', []).append(child)
            out['nodes'].append(dict(mesh=mesh_id,extensions={OPACITY:dict(
                schemaVersion=1,opacity=normalized[axis][0])}))
            ext['channels'].append(dict(node=child,sampler=samplers[axis]))
        bound += 1
    if not bound:
        raise ValueError('No rigid instance uses the source material')
    return out


def convert(source, config, output):
    source, config, output = (p.resolve() for p in (source, config, output))
    if (source == config or output in (source, config) or output.exists()
            or source.parent != output.parent or source.suffix.lower() not in ('.glb','.gltf')
            or source.suffix.lower() != output.suffix.lower()):
        raise ValueError('Use a new output beside the source with the same model format')
    document, tail = read_asset(source)
    result = bind_curve(document,json.loads(config.read_bytes()))
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        candidate = Path(staging)/output.name
        write_asset(candidate,result,tail)
        # The completed file and destination share a volume. Linking publishes
        # the entire model atomically and fails if another writer won the name.
        os.link(candidate,output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input',type=Path,required=True)
    parser.add_argument('--curve',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args = parser.parse_args()
    convert(args.input,args.curve,args.output)
