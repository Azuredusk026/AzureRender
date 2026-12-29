"""Isolated character surfaces, constant HDR probes and expected samples."""
import json
import struct

import numpy as np

from create_visibility_fixture import component, surface


PROBE_RGB = np.array([8., 4., 2.])
LINEAR_BUDGET = .004
CHARACTER_BUDGET = .0005
ROI = (slice(60, 68), slice(60, 68))


def linear(image):
    encoded = image.astype(np.float64) / 255
    return np.where(encoded <= .04045, encoded / 12.92,
                    ((encoded + .055) / 1.055) ** 2.4)


def definitions():
    # F0 and material weights are the existing public surface policy. The
    # constant HDR source makes the oracle independent of projection and LOD.
    return [
        dict(name='pbr-on', material='pbr', f0=.08, weight=1, controlOnly=True),
        dict(name='pbr-off', material='pbr', f0=.08, weight=1, probe=False),
        dict(name='skin-full', material='skin', f0=.0256, weight=.05),
        dict(name='skin-half', material='skin', f0=.0256, weight=.05, strength=.5),
        dict(name='skin-zero', material='skin', f0=.0256, weight=.05, strength=0),
        dict(name='skin-off', material='skin', f0=.0256, weight=.05, probe=False),
        dict(name='face-full', material='face', f0=.0176, weight=.03),
        dict(name='hair-full', material='hair', f0=.024, weight=.08),
        dict(name='fabric-full', material='fabric', f0=.08, weight=1),
        dict(name='legacy-face', material='face', version=1, f0=.0176, weight=1),
        dict(name='face-qa-disabled', material='face', f0=.0176, weight=.03, disabled=True),
        dict(name='pbr-qa-disabled', material='pbr', f0=.08, weight=1, disabled=True),
        dict(name='skin-beauty', material='skin', f0=.0256, weight=.05, isolation='beauty'),
    ]


def expected(case):
    if not case.get('probe', True) or case.get('disabled', False):
        return np.zeros(3)
    if case.get('controlOnly'):
        return None
    strength = case.get('strength', 1) if case.get('version', 2) >= 2 else 1
    return PROBE_RGB * case['f0'] * case['weight'] * strength


def prepare(root, case):
    assets = root / 'assets'
    assets.mkdir(parents=True)
    surface(assets / 'surface.gltf')
    model = json.loads((assets / 'surface.gltf').read_text())
    material = model['materials'][0]
    material['name'] = 'ProbeControl'
    material['pbrMetallicRoughness'].update(
        baseColorFactor=[.2, .3, .4, 1], metallicFactor=0, roughnessFactor=1)
    if case['material'] != 'pbr':
        material['extras'] = {'azureRenderMaterial': {
            'schemaVersion': case.get('version', 2), 'class': case['material'],
            'features': [], 'styleParameters': [0, 0, case.get('strength', 1), 0]}}
    (assets / 'surface.gltf').write_text(json.dumps(model))
    texel = struct.pack('<4e', *PROBE_RGB, 1)
    (assets / 'probe.azenv').write_bytes(b'AZENV001' + struct.pack('<III', 2, 1, 1) + texel * 2)
    level = {'schemaVersion': 1, 'id': case['name'], 'sceneType': 'character',
        'resources': [{'id': 'surface', 'asset': 'assets:/surface.gltf'}],
        'nodes': [
            {'id': 'surface', 'resourceId': 'surface', 'components': {
                'azure.transform': component('azure.transform', {'translation': [0, 0, 0]})}},
            {'id': 'camera', 'components': {
                'azure.transform': component('azure.transform', {'translation': [0, 0, 3]}),
                'azure.camera': component('azure.camera', {'enabled': True, 'priority': 1,
                    'fieldOfView': 55, 'nearPlane': .1, 'farPlane': 20})}}],
        'lights': [], 'renderSettings': {
            'sceneLighting': True, 'skyIntensity': 0, 'cameraNear': .1, 'cameraFar': 20,
            'shadowDistance': 20, 'platform': False, 'stylized': False,
            'silhouetteOutline': False, 'innerOutline': False, 'bloomEnabled': False,
            'antiAliasing': 0, 'exposure': 0, 'toneMapping': False, 'contrast': 1,
            'saturation': 1}}
    if case.get('probe', True):
        level['reflectionProbe'] = {'version': 1, 'texture': 'assets:/probe.azenv',
            'center': [0, 0, 0], 'halfExtents': [4, 4, 4], 'capturePosition': [0, 0, 0],
            'intensity': 1, 'blendDistance': 0, 'boxProjection': False}
    (assets / 'scene.azurelevel').write_text(json.dumps(level))
    project = root / 'test.azureproject'
    project.write_text(json.dumps({'schemaVersion': 1, 'id': 'character-probe',
        'name': 'Character reflection controls', 'mounts': [{'name': 'assets', 'path': 'assets'}],
        'startupScene': 'assets:/scene.azurelevel'}))
    return project
