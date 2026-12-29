"""Generate controlled projected-hair materials and their reference values."""
import base64
import copy
from io import BytesIO
import json
import math
import struct

import numpy as np
from PIL import Image

from create_visibility_fixture import component
from endfield_native.projected_hair import project_coordinates, project_normal, evaluate_energy, virtual_half_vector


SIZE = 128
FOV = 55
CAMERA = np.array([0., 0., 3.])
BUDGET = .008
LIGHT_INTENSITY = .5
CONTROL = (137, 188, 225, 255)
RAMP_ROWS = ((255, 16, 0), (192, 64, 8), (128, 128, 16), (64, 192, 32),
             (16, 255, 64), (8, 192, 128), (16, 128, 192), (32, 64, 255))
RAMP = np.asarray([[tuple(round(c * gain) for c in row) + (255,)
                    for gain in (.4, .6, .8, 1)] for row in RAMP_ROWS], dtype=np.uint8)


def linear(value):
    value = np.asarray(value, dtype=float) / 255
    return np.where(value <= .04045, value / 12.92, ((value + .055) / 1.055) ** 2.4)


def normalized(value):
    value = np.asarray(value, dtype=float)
    return value / np.linalg.norm(value)


def rotation(degrees):
    angle = math.radians(degrees)
    c, s = math.cos(angle), math.sin(angle)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1.]])


def cases():
    default = {'mirror': False, 'rotation': 0, 'reverse': False, 'local': False,
        'dark': False, 'disabled': False, 'fixed': False, 'control': False,
        'left': {'r': 0, 'g': 128, 'a': 0, 'normal': (128, 128, 128, 128),
                 'surfaceScale': 0, 'specularScale': 0},
        'right': {'r': 255, 'g': 128, 'a': 0, 'normal': (128, 128, 128, 128),
                  'surfaceScale': 0, 'specularScale': 0}}
    result = []
    for name in ('baseline', 'reverse-light', 'zero-parameters', 'secondary-directional',
                 'secondary-local', 'split-normals', 'mirrored', 'rotated',
                 'dark', 'disabled', 'fixed', 'linear-control', 'frame-identity', 'frame-turned', 'frame-turned-fixed',
                 'virtual-main','virtual-fixed','virtual-zero-gain','virtual-point','virtual-control',
                 'fractional-frame','fractional-frame-mirrored','tangent-normal-control','tangent-normal','tangent-normal-fixed'):
        case = copy.deepcopy(default)
        case['name'] = name
        if name == 'reverse-light': case['reverse'] = True
        if name == 'zero-parameters':
            for side in ('left', 'right'): case[side].update(g=0, a=0)
        if name.startswith('secondary-'):
            case['left'].update(g=0, a=128)
            case['local'] = name == 'secondary-local'
        if name == 'split-normals':
            case['left'].update(normal=(216, 70, 128, 128), surfaceScale=1)
            case['right'].update(normal=(128, 128, 192, 128), specularScale=1)
        if name == 'mirrored': case['mirror'] = True
        if name == 'rotated': case['rotation'] = 90
        for flag in ('dark', 'disabled', 'fixed'):
            if name == flag: case[flag] = True
        if name == 'linear-control': case['control'] = True
        if name.startswith('frame-'):
            case['materialFrame']=90 if 'turned' in name else 0
            if name.endswith('-fixed'):case['fixed']=True
        if name.startswith('virtual-'):
            case['virtual']=name!='virtual-control';case['objectGain']=0 if name=='virtual-zero-gain' else 1
            case['fixed']=name=='virtual-fixed';case['local']=name=='virtual-point'
            case['lightY']=.6;case['primaryShift']=-1/3
        if name.startswith('fractional-'):
            case.update(materialFrame=45,primaryShift=.02,mirror=name.endswith('mirrored'))
            case['left'].update(r=94,g=200);case['right'].update(r=160,g=200)
        if name.startswith('tangent-normal'):
            case.update(primaryShift=-.5,tangentSign=1 if name.endswith('control') else -1,fixed=name.endswith('fixed'))
            for side in ('left','right'):case[side].update(r=0,normal=(128,128,128,192),specularScale=1)
        result.append(case)
    return result


def samples(case):
    # Pixel centres map to fixed points strictly inside each panel. A rigid
    # image-space rotation/reflection follows the corresponding model change.
    result = []
    for side, start in (('left', 44), ('right', 80)):
        for y in range(62, 66):
            for x in range(start, start + 4):
                px, py = x, y
                if case['mirror']: px = SIZE - 1 - px
                if case['rotation'] == 90: px, py = py, SIZE - 1 - px
                result.append((side, px, py))
    return result


def ramp_sample(uv):
    height, width = RAMP.shape[:2]
    pixel = np.asarray(uv) * (width, height) - .5
    first = np.floor(pixel).astype(int)
    fraction = pixel - first
    color = np.zeros(3)
    rows = set()
    for dy in range(2):
        for dx in range(2):
            x = min(max(first[0] + dx, 0), width - 1)
            y = min(max(first[1] + dy, 0), height - 1)
            weight = (fraction[0] if dx else 1 - fraction[0]) * (fraction[1] if dy else 1 - fraction[1])
            color += RAMP[y, x, :3] / 255 * weight
            if weight > 1e-10: rows.add(int(y))
    return color, sorted(rows)


def expectation(case):
    result = []
    turn = rotation(case['rotation'])
    mirror = np.diag([-1., 1., 1.]) if case['mirror'] else np.eye(3)
    frame = turn @ mirror
    object_frame=frame @ rotation(case.get('materialFrame',0))
    tangent = (*tuple(frame[:, 0]), -1 if case['mirror'] else 1)
    bitangent = np.cross((0, 0, 1), tangent[:3]) * tangent[3]
    light_y=case.get('lightY',.04)
    light = turn @ np.array([0., -light_y if case['reverse'] else light_y, math.sqrt(1 - light_y**2)])
    point_light = turn @ np.array([0., .16, 4.])
    projection_scale = math.tan(math.radians(FOV) * .5) * CAMERA[2]
    for side, x, y in samples(case):
        point = np.array([((x + .5) / SIZE * 2 - 1) * projection_scale,
                          (1 - (y + .5) / SIZE * 2) * projection_scale, 0])
        local_point = np.linalg.inv(frame) @ point
        assert (-.9 < local_point[0] < 0) if side == 'left' else (0 < local_point[0] < .9)
        assert abs(local_point[1]) < .9
        source = case[side]
        view = normalized(CAMERA - point)
        direction = normalized(point_light - point) if case['local'] else light
        n=project_normal(encoded=(source['normal'][2]/255,1-source['normal'][3]/255),
            scale=source['specularScale'],normal=(0,0,1),tangent=tangent,tangent_sign=case.get('tangentSign',1))
        parameters = (source['r'] / 255, source['g'] / 255, 37 / 255, source['a'] / 255)
        half=virtual_half_vector(view=view,light=direction,object_x=object_frame[:,0],object_y=object_frame[:,1],object_z=object_frame[:,2],blend=1) if case.get('virtual') and not case['local'] else normalized(view+direction)
        coordinates = project_coordinates(half_vector=half,
            highlight_normal=n, view=view, source_parameters=parameters, tangent=tangent,
            object_x=object_frame[:, 0], object_y=object_frame[:, 1], object_z=object_frame[:, 2],
            primary_shift=case.get('primaryShift',0), secondary_shift=0, range2=1, edge_fade_power=2, direction_x=0,
            tangent_sign=case.get('tangentSign',1))
        ramp, rows = ramp_sample(coordinates.uv)
        energy = evaluate_energy(coordinates, ramp, parameters, 1, (0, 0, .5))
        attenuation = 1.
        if case['local']:
            distance = float(np.linalg.norm(point_light - point))
            attenuation = max(1 - distance / 10, 0)**2 / (1 + distance * distance * .12)
        expected = (np.asarray(energy.primary) + (0 if case['local'] else np.asarray(energy.secondary)))
        expected *= LIGHT_INTENSITY * attenuation * 3  # hair-kk isolation multiplier
        expected *= case.get('objectGain',1)
        if case['dark'] or case['disabled']: expected[:] = 0
        if case['control']: expected = linear(CONTROL[:3])
        assert np.isfinite(expected).all() and (expected >= 0).all() and (expected < 1).all()
        result.append({'side': side, 'pixel': [x, y], 'worldPoint': point.tolist(),
            'uv': list(coordinates.uv), 'rampRows': rows, 'linearRgb': expected.tolist()})
    return result


def image_uri(image):
    stream = BytesIO()
    image.save(stream, format='PNG')
    return 'data:image/png;base64,' + base64.b64encode(stream.getvalue()).decode()


def model(case):
    binary = bytearray()
    views, accessors, primitives, materials, images, textures = [], [], [], [], [], []

    def accessor(values, components, kind, *, indices=False, bounds=False):
        while len(binary) % 4: binary.append(0)
        start = len(binary)
        flattened = np.asarray(values).reshape(-1).tolist()
        binary.extend(struct.pack('<' + ('H' if indices else 'f') * len(flattened), *flattened))
        views.append({'buffer': 0, 'byteOffset': start, 'byteLength': len(binary) - start})
        value = {'bufferView': len(views) - 1, 'componentType': 5123 if indices else 5126,
                 'count': len(flattened) // components, 'type': kind}
        if bounds:
            array = np.asarray(values)
            value.update(min=array.min(axis=0).tolist(), max=array.max(axis=0).tolist())
        accessors.append(value)
        return len(accessors) - 1

    def texture(image):
        images.append({'uri': image_uri(image)})
        textures.append({'source': len(images) - 1})
        return len(textures) - 1

    albedo = texture(Image.new('RGBA', (2, 2), CONTROL))
    ramp = texture(Image.fromarray(RAMP, 'RGBA'))
    for side, left, right in (('left', -.9, 0), ('right', 0, .9)):
        data = case[side]
        parameters = texture(Image.new('RGBA', (2, 2), (data['r'], data['g'], 37, data['a'])))
        normals = texture(Image.new('RGBA', (2, 2), data['normal']))
        materials.append({'name': side, 'doubleSided': True,
            'pbrMetallicRoughness': {'baseColorTexture': {'index': albedo},
                'metallicFactor': 0, 'roughnessFactor': 1},
            'extras': {'azureRenderMaterial': {'schemaVersion': 2, 'class': 'hair',
                'features': ['hair-anisotropy', 'hair-projected-ramp'], 'featureParameters': [0, 1, 0, 0],
                'hair': {'power': 200, 'strength': 4, 'rampRow': 3, 'strandShift': .1,
                    'upperLimit': 16, 'dataTexture': normals, 'dataNormalY': 'positive',
                    'projectedRamp': {'schemaVersion': 1, 'parameterTexture': parameters, 'rampTexture': ramp,
                        'primaryShift': case.get('primaryShift',0), 'secondaryShift': 0, 'intensity': 1, 'secondaryRange': 1,
                        'edgeFade': 2, 'specularNormalScale': data['specularScale'],
                        'surfaceNormalScale': data['surfaceScale'], 'directionX': 0,
                        'secondaryColor': [0, 0, .5], 'objectBasis': [1, 0, 0, 0, 1, 0, 0, 0, 1]}}}}})
        positions = [(left, -.9, 0), (right, -.9, 0), (right, .9, 0), (left, .9, 0)]
        attributes = {'POSITION': accessor(positions, 3, 'VEC3', bounds=True),
            'NORMAL': accessor([(0, 0, 1)] * 4, 3, 'VEC3'),
            'TANGENT': accessor([(1, 0, 0, 1)] * 4, 4, 'VEC4'),
            'TEXCOORD_0': accessor([(.5, .5)] * 4, 2, 'VEC2')}
        primitives.append({'attributes': attributes, 'indices': accessor([0, 1, 2, 0, 2, 3], 1, 'SCALAR', indices=True),
                           'material': len(materials) - 1})
    frame_nodes=[]
    if 'tangentSign' in case:
        for material in materials:material['extras']['azureRenderMaterial']['hair']['projectedRamp']['tangentSign']=case['tangentSign']
    if case.get('virtual'):
        for material in materials:material['extras']['azureRenderMaterial']['hair']['projectedRamp']['virtualLight']={
            'schemaVersion':1,'blend':1,'objectGain':case['objectGain']}
    if 'materialFrame' in case:
        angle=math.radians(case['materialFrame'])*.5
        frame_nodes=[{'name':'HairFrame','rotation':[0,0,math.sin(angle),math.cos(angle)]}]
        for material in materials:material['extras']['azureRenderMaterial']['hair']['projectedRamp']['frame']={
            'schemaVersion':1,'node':'HairFrame','basis':[1,0,0,0,1,0,0,0,1]}
    return {'asset': {'version': '2.0', 'generator': 'Azure projected hair contract fixture',
            'extras': {'license': 'CC0-1.0'}}, 'scene': 0, 'scenes': [{'nodes': [0]}],
        'nodes': [{'mesh': 0}]+frame_nodes, 'meshes': [{'primitives': primitives}], 'materials': materials,
        'images': images, 'textures': textures, 'bufferViews': views, 'accessors': accessors,
        'buffers': [{'byteLength': len(binary), 'uri': 'data:application/octet-stream;base64,'
                     + base64.b64encode(binary).decode()}]}


def prepare(case, root):
    assets = root / 'assets'
    assets.mkdir(parents=True)
    (assets / 'panels.gltf').write_text(json.dumps(model(case)), encoding='utf8')
    turn = rotation(case['rotation'])
    light_y=case.get('lightY',.04)
    direction = turn @ np.array([0, -light_y if case['reverse'] else light_y, math.sqrt(1 - light_y**2)])
    point = turn @ np.array([0, .16, 4.])
    level = {'schemaVersion': 1, 'id': case['name'], 'sceneType': 'character',
        'renderSettings': {'platform': False, 'background': False, 'silhouetteOutline': False,
            'innerOutline': False, 'stylized': False, 'sceneLighting': True,
            'skyIntensity': 0, 'bloomEnabled': False, 'antiAliasing': 0,
            'exposure': 0, 'toneMapping': False, 'contrast': 1, 'saturation': 1},
        'resources': [{'id': 'panels', 'asset': 'assets:/panels.gltf'}],
        'nodes': [{'id': 'panels', 'resourceId': 'panels', 'components': {
            'azure.transform': component('azure.transform', {'translation': [0, 0, 0],
                'rotation': [0, 0, case['rotation']], 'scale': [-1, 1, 1] if case['mirror'] else [1, 1, 1]})}},
            {'id': 'camera', 'components': {'azure.transform': component('azure.transform', {'translation': CAMERA.tolist()}),
                'azure.camera': component('azure.camera', {'enabled': True, 'priority': 1, 'fieldOfView': FOV})}},
            {'id': 'light', 'components': {'azure.transform': component('azure.transform', {'translation': point.tolist()})}}],
        'lights': [{'id': 'light', 'nodeId': 'light', 'color': [1, 1, 1],
            'intensity': LIGHT_INTENSITY, 'radius': 10, 'enabled': not case['dark'],
            'shape': {'type': 'point' if case['local'] else 'directional',
                'direction': (-direction).tolist(), 'falloff': 'legacy'}}]}
    (assets / 'scene.azurelevel').write_text(json.dumps(level), encoding='utf8')
    project = root / 'test.azureproject'
    project.write_text(json.dumps({'schemaVersion': 1, 'id': case['name'], 'name': 'Projected hair fixture',
        'mounts': [{'name': 'assets', 'path': 'assets'}], 'startupScene': 'assets:/scene.azurelevel'}), encoding='utf8')
    expected = expectation(case)
    (root / 'expected.json').write_text(json.dumps({'case': case, 'samples': expected,
        'outputEncoding': 'sRGB', 'maximumLinearError': BUDGET}, indent=2), encoding='utf8')
    return project, expected
