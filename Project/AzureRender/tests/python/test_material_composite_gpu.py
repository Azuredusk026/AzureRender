"""Verify linear multiply overlays through the production Player and glTF path."""
import engine_paths
import argparse
import base64
import copy
import hashlib
import json
import os
import shutil
from pathlib import Path
import re
import subprocess
import struct
import tempfile

import numpy as np
from PIL import Image
from create_visibility_fixture import surface, component


def linear(image):
    value = image.astype(np.float64) / 255
    return np.where(value <= .04045, value / 12.92, ((value + .055) / 1.055) ** 2.4)


# Only the default workflow has a resumable capture order.
COMPOSITE_CASES = '''
hidden zero half full node-zero node-half combined-alpha coplanar mirror double-back alpha-over
depth-hidden culled-back fixed eye-receiver non-eye-receiver eye-receiver-occluded
face-receiver face-receiver-fixed eye-under-face-control generic-under-face-control
face-under-eye-control face-under-face-occluded beauty-hidden beauty-light-off beauty-full
normals-hidden normals-opaque-control normals-overlay
depth-attachment-hidden depth-attachment-opaque-control depth-attachment-overlay
'''.split()


class PrefixComplete(Exception):
    pass


def run(player, root, *, legacy_alpha_red=False, expected_validation='any', receiver_msaa_only=False,
        nearest_depth_only=False, stage_count=0):
    from gpu_capture_prefix import CapturePrefix, digest, evidence
    chain = CapturePrefix(player, __file__, COMPOSITE_CASES,
                          {'expectedValidation': expected_validation}, stage_count)
    if chain.enabled and (legacy_alpha_red or receiver_msaa_only or nearest_depth_only):
        raise ValueError('Capture segments require the default composite suite')
    evidence_rows = {}
    root.mkdir(parents=True, exist_ok=False)
    assets = root / 'assets'
    assets.mkdir()
    surface(assets / 'rear.gltf', double_sided=True)
    rear = json.loads((assets / 'rear.gltf').read_text())
    rear['materials'][0]['pbrMetallicRoughness']['baseColorFactor'] = [.64, .36, .16, 1]
    if receiver_msaa_only:
        (assets / 'background.gltf').write_text(json.dumps(rear))
    surface(assets / 'overlay.gltf', sloped=True)
    template = json.loads((assets / 'overlay.gltf').read_text())
    Image.new('RGBA', (1, 1), (255, 255, 255, 128)).save(assets / 'alpha.png')
    if nearest_depth_only:
        coverage_strip = Image.new('RGBA', (2, 1), (255, 255, 255, 0))
        coverage_strip.putpixel((1, 0), (255, 255, 255, 255))
        coverage_strip.save(assets / 'depth-coverage.png')
    # Constant public-format fixtures cover both indirect-light additions.
    cell = struct.pack('<16f', 0, 0, 0, .12, 0, 0, 0, .08,
                       0, 0, 0, .04, 1, 0, 0, 0)
    (assets / 'field.aziv').write_bytes(
        struct.pack('<8s4f3I', b'AZIV0001', -4, -4, -4, 8, 2, 2, 2) + cell * 8)
    (assets / 'probe.azenv').write_bytes(
        b'AZENV001' + struct.pack('<III', 2, 1, 1)
        + struct.pack('<8e', .1, .18, .3, 1, .1, .18, .3, 1))
    project = root / 'test.azureproject'
    project.write_text(json.dumps({'schemaVersion': 1, 'id': 'material-composite',
        'name': 'Multiply overlay contract', 'mounts': [{'name': 'assets', 'path': 'assets'}],
        'startupScene': 'assets:/scene.azurelevel'}))
    records = []
    frames = {}
    tint = np.array([.25, .5, .75])
    metrics = {}
    failures = []
    limitations = [
        'PNG RGB checks do not read destination alpha or raw normal RGBA.',
        'Selection, shadow casting, mixed transparent ordering and resize are not GPU-verified by this script.',
        'Beauty enables GI and a reflection probe together; their separate contributions are not isolated.',
    ]

    def finish(**extra):
        summary = {'metrics': metrics, 'failures': failures, 'captures': records,
            'limitations': limitations, 'legacyAlphaRed': legacy_alpha_red,
            'expectedValidation': expected_validation,
            'lightingAssetSha256': {name: hashlib.sha256((assets / name).read_bytes()).hexdigest()
                                   for name in ('field.aziv', 'probe.azenv')},
            'playerSha256': hashlib.sha256(player.read_bytes()).hexdigest(), **extra}
        (root / 'summary.json').write_text(json.dumps(summary, indent=2))
        print(json.dumps({'metrics': metrics, 'failures': failures,
            'captures': len(records), 'validationEnabled': all(row['validationEnabled'] for row in records), **extra}))

    def capture(name, alpha=1, *, visible=True, multiply=True, opacity=1,
                mirror=False, reverse=False, double=False, behind=False,
                fixed=False, isolation='albedo', material_class='overlay',
                scene_lighting=True, texture_alpha=False, opaque=False,
                lighting=False, light_enabled=True, coplanar=False,
                rear_class='generic', receiver_filter=None, coverage_scale=1, split_overlay=False,
                depth_layers=(), nearest_depth=False, nearest_msaa=False, layer_coverage=()):
        assert not (opaque and multiply), 'opaque control must use the ordinary material path'
        assert not (coplanar and behind), 'a card cannot be both coplanar and behind'
        model = copy.deepcopy(rear if coplanar else template)
        material = model['materials'][0]
        material.update(alphaMode='OPAQUE' if opaque else 'BLEND', doubleSided=double)
        material['pbrMetallicRoughness']['baseColorFactor'] = [*tint, alpha]
        profile = {'schemaVersion': 2, 'class': material_class,
                   'features': ['overlay'] if material_class == 'overlay' else []}
        if multiply:
            profile['features'].append('multiply-composite')
            profile['composite'] = {'schemaVersion': 1, 'mode': 'multiply'}
            if receiver_filter:
                profile['composite'].update(receiver=receiver_filter, coverageScale=coverage_scale)
            if nearest_depth:
                profile['composite']['depthPrepass'] = True
        material['extras'] = {'azureRenderMaterial': profile}
        if depth_layers:
            # Put the sheets in one draw. Both are in front of the receiver.
            positions = [(x, y, depth) for depth in depth_layers
                         for x, y in ((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5))]
            count = len(positions)
            indices = [vertex for start in range(0, count, 4)
                       for vertex in (start, start + 1, start + 2, start, start + 2, start + 3)]
            binary = struct.pack(f'<{count * 6}f{len(indices)}H',
                *(value for position in positions for value in position), *((0., 0., 1.) * count), *indices)
            model['buffers'][0].update(
                byteLength=len(binary), uri='data:application/octet-stream;base64,' + base64.b64encode(binary).decode())
            for i, (offset, length) in enumerate(((0, count * 12), (count * 12, count * 12),
                                                 (count * 24, len(indices) * 2))):
                model['bufferViews'][i].update(byteOffset=offset, byteLength=length)
            model['accessors'][0].update(count=count, min=[-.5, -.5, min(depth_layers)],
                                        max=[.5, .5, max(depth_layers)])
            model['accessors'][1]['count'] = count
            model['accessors'][2]['count'] = len(indices)
        receiver = copy.deepcopy(rear)
        if rear_class != 'generic':
            receiver['materials'][0]['extras'] = {'azureRenderMaterial': {
                'schemaVersion': 2, 'class': rear_class, 'features': []}}
        (assets / 'rear.gltf').write_text(json.dumps(receiver))
        if texture_alpha or layer_coverage:
            # White texture data isolates coverage. Each depth sheet can be
            # assigned to one of two texel centers with a constant UV.
            if layer_coverage:
                assert len(layer_coverage) == len(depth_layers)
                coords = [uv for covered in layer_coverage for _ in range(4)
                          for uv in (.75 if covered else .25, .5)]
            else:
                coords = [0, 0, 1, 0, 1, 1, 0, 1]
            uv = struct.pack(f'<{len(coords)}f', *coords)
            buffer_index, view_index, accessor_index = (
                len(model['buffers']), len(model['bufferViews']), len(model['accessors']))
            model['buffers'].append({'byteLength': len(uv),
                'uri': 'data:application/octet-stream;base64,' + base64.b64encode(uv).decode()})
            model['bufferViews'].append({'buffer': buffer_index, 'byteLength': len(uv)})
            model['accessors'].append({'bufferView': view_index, 'componentType': 5126,
                                      'count': len(coords) // 2, 'type': 'VEC2'})
            model['meshes'][0]['primitives'][0]['attributes']['TEXCOORD_0'] = accessor_index
            model['images'] = [{'uri': 'alpha.png'}]
            model['textures'] = [{'source': 0}]
            if layer_coverage:
                model['images'][0]['uri'] = 'depth-coverage.png'
                model['textures'][0]['sampler'] = 0
                model['samplers'] = [{'magFilter': 9728, 'minFilter': 9728, 'wrapS': 33071, 'wrapT': 33071}]
            material['pbrMetallicRoughness']['baseColorTexture'] = {'index': 0}
        model['extensionsUsed'] = ['AZURE_node_opacity']
        model['nodes'][0]['extensions'] = {'AZURE_node_opacity': {'schemaVersion': 1, 'opacity': opacity}}
        (assets / 'overlay.gltf').write_text(json.dumps(model))
        nodes = [
            {'id': 'rear', 'resourceId': 'rear', 'components': {
                'azure.transform': component('azure.transform', {'translation': [0, 0, -1], 'scale': [4, 4, 4]})}},
            {'id': 'overlay', 'resourceId': 'overlay', 'components': {
                'azure.transform': component('azure.transform', {
                    'translation': [0, 0, -1 if coplanar else (-2 if behind else 0)],
                    'rotation': [0, 180 if reverse else 0, 0],
                    'scale': [-1 if mirror else 1, 1, 1]}),
                'azure.renderable': component('azure.renderable', {'visible': visible})}},
            {'id': 'camera', 'components': {
                'azure.transform': component('azure.transform', {'translation': [0, 0, 3]}),
                'azure.camera': component('azure.camera', {'enabled': True, 'priority': 1,
                    'fieldOfView': 55, 'nearPlane': .1, 'farPlane': 20})}}]
        level = {'schemaVersion': 1, 'id': name, 'sceneType': 'character', 'lights': [],
            'resources': [{'id': 'rear', 'asset': 'assets:/rear.gltf'},
                          {'id': 'overlay', 'asset': 'assets:/overlay.gltf'}],
            'nodes': nodes, 'renderSettings': {'sceneLighting': scene_lighting, 'skyIntensity': 0,
                'cameraNear': .1, 'cameraFar': 20, 'shadowDistance': 20,
                'platform': False, 'silhouetteOutline': False, 'innerOutline': False,
                'stylized': False, 'bloomEnabled': False, 'antiAliasing': 0,
                'exposure': 0, 'toneMapping': False, 'contrast': 1, 'saturation': 1,
                'diagnosticView': {'world-normal': 1, 'depth': 4}.get(isolation, 0)}}
        if receiver_msaa_only:
            nodes[0]['components']['azure.transform']['data'].update(
                translation=[-1 + .5/64, 0, -1], scale=[2, 2, 2])
            if split_overlay:
                nodes[1]['components']['azure.transform']['data']['translation'][0] = .5 + .5/64
            camera = nodes[2]['components']['azure.camera']
            camera['version'] = 2
            camera['data'].update(orthographic=True, orthographicHeight=2)
            level['renderSettings'].update(schemaVersion=19, antiAliasing=4)
            level['resources'].append({'id': 'background', 'asset': 'assets:/background.gltf'})
            nodes.append({'id': 'background', 'resourceId': 'background', 'components': {
                'azure.transform': component('azure.transform', {'translation': [0, 0, -2], 'scale': [4, 4, 4]})}})
        if nearest_msaa:
            level['renderSettings'].update(schemaVersion=19, antiAliasing=4)
        if lighting:
            nodes.append({'id': 'light', 'components': {
                'azure.transform': component('azure.transform', {'translation': [0, 0, 2]})}})
            level['lights'] = [{'id': 'light', 'nodeId': 'light', 'color': [1, 1, 1],
                                'intensity': 4, 'radius': 10, 'enabled': light_enabled}]
            level['irradianceVolume'] = {'version': 1, 'asset': 'assets:/field.aziv',
                                         'enabled': True, 'intensity': 1}
            level['reflectionProbe'] = {'version': 1, 'texture': 'assets:/probe.azenv',
                'center': [0, 0, 0], 'halfExtents': [4, 4, 4], 'capturePosition': [0, 0, 0],
                'intensity': 1, 'blendDistance': 0, 'boxProjection': False}
        (assets / 'scene.azurelevel').write_text(json.dumps(level))
        output = chain.folder(name, root / name)
        replay = name in chain.rows
        if not replay:
            output.mkdir()
        entry = project
        if chain.enabled:
            # The scene and both meshes are rewritten at each step.
            entry = output / 'fixture' / project.name
            paths = [project, *sorted(assets.glob('*'))]
            inputs = {'fixture/' + p.relative_to(root).as_posix(): digest(p) for p in paths}
            if not replay:
                for path in paths:
                    dst = entry.parent / path.relative_to(root)
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(path, dst)
        command = [str(player.resolve()), '--project', str(entry.resolve()),
            '--width', '128', '--height', '128', '--capture-dir', str((output / 'frames').resolve()),
            '--capture-frames', '1', '--fixed-frame-step', '--qa-camera', 'scene',
            '--qa-light', 'scene', '--qa-isolation', isolation,
            '--runtime-report', str((output / 'runtime.json').resolve())]
        if fixed:
            command += ['--disable-bindless', '--disable-compute-skinning', '--disable-parallel-recording']
        if replay:
            row = chain.load(name, command)
            exit_code = row['exitCode']
            log = (output / 'player.log').read_text(encoding='utf8')
        else:
            (output / 'command.json').write_text(json.dumps(command, indent=2))
            result = subprocess.run(command, capture_output=True, encoding='utf8', errors='replace', timeout=120)
            exit_code = result.returncode
            log = result.stdout + result.stderr
            (output / 'player.log').write_text(log, encoding='utf8')
        if chain.enabled:
            inputs['command.json'] = digest(output / 'command.json')
            if json.loads((output / 'command.json').read_text()) != command:
                raise ValueError('Launch command changed: ' + name)
            if replay and row['inputSha256'] != inputs:
                raise ValueError('Regenerated project differs: ' + name)
        assert exit_code == 0 and not re.search(r'VUID-|Validation (?:Error|Warning)|\[error\]', log), name + '\n' + log[-3000:]
        validation_enabled='Validation layer: enabled' in log
        if expected_validation!='any':
            assert validation_enabled==(expected_validation=='enabled'), (name, 'validation layer configuration')
        assert 'Allocator after unload: buffers=0 images=0' in log, name
        report = json.loads((output / 'runtime.json').read_text())
        assert not report['scriptErrors'] and not report['presentationErrors'], name
        manifest_path = output / 'frames/capture_manifest.json'
        manifest = json.loads(manifest_path.read_text())
        if receiver_msaa_only or nearest_msaa:
            assert manifest['rasterizationSamples'] == manifest['snapshotRasterizationSamples'] == 4, name
        expected_view = {'world-normal': 'world-normal', 'depth': 'depth'}.get(isolation, 'beauty')
        assert manifest['qaIsolation'] == isolation, (name, 'isolation overridden', manifest['qaIsolation'])
        assert manifest['diagnosticView'] == expected_view, (name, 'diagnostic view overridden', manifest['diagnosticView'])
        assert manifest['qaCamera'] == 'scene', (name, 'scene camera overridden')
        assert np.allclose(manifest['qaCameraPosition'], [0, 0, 3], atol=1e-6), name
        assert np.allclose(manifest['qaCameraTarget'], [0, 0, 2], atol=1e-6), name
        assert abs(manifest['cameraNear'] - .1) < 1e-6 and abs(manifest['cameraFar'] - 20) < 1e-6, name
        frame = output / 'frames/frame_000000.png'
        frames[name] = np.asarray(Image.open(frame).convert('RGB'), dtype=np.int16)
        records.append({'name': name, 'imageSha256': hashlib.sha256(frame.read_bytes()).hexdigest(),
            'materialSha256': hashlib.sha256((assets / 'overlay.gltf').read_bytes()).hexdigest(),
            'levelSha256': hashlib.sha256((assets / 'scene.azurelevel').read_bytes()).hexdigest(),
            'manifestSha256': hashlib.sha256(manifest_path.read_bytes()).hexdigest(),
            'qaIsolation': manifest['qaIsolation'], 'diagnosticView': manifest['diagnosticView'],
            'materialClass': material_class, 'sceneLighting': scene_lighting,
            'multiply': multiply, 'visible': visible,
            'lighting': lighting, 'lightEnabled': lighting and light_enabled,
            'coplanar': coplanar,
            'effectiveAlpha': alpha * opacity * (128 / 255 if texture_alpha else 1),
            'validationEnabled': validation_enabled})
        if chain.enabled:
            chain.collect(name, output, command, inputs, exit_code)
            evidence_rows[name] = dict(root=str(output), command=command, exitCode=exit_code,
                                       artifacts=evidence(output, inputs, command, False))
            if stage_count and len(records) == stage_count:
                if failures:
                    raise AssertionError(failures)
                chain.finish(root, [item['name'] for item in records])
                finish(status='staged')
                raise PrefixComplete
        return frames[name][54:74, 54:74]

    if nearest_depth_only:
        options = {'rear_class': 'face', 'receiver_filter': 'face'}
        hidden = linear(capture('nearest-hidden', visible=False, **options))
        single = linear(capture('nearest-single', depth_layers=(.1,), **options))
        legacy = linear(capture('nearest-legacy-multiple', depth_layers=(-.1, .1), **options))
        metrics['singleLinearMaximumError'] = float(np.abs(single - hidden * tint).max())
        metrics['legacyLinearMaximumError'] = float(np.abs(legacy - hidden * tint * tint).max())
        assert max(metrics.values()) < .008, metrics
        assert float(np.abs(legacy - single).max()) > .08, 'Fixture must distinguish a repeated multiplication'
        finish()
        for label, layers in (('far-first', (-.1, .1)), ('near-first', (.1, -.1))):
            actual = linear(capture('nearest-' + label, depth_layers=layers, nearest_depth=True, **options))
            error = float(np.abs(actual - single).max())
            metrics[label] = error
            if error > .008:
                failures.append(label + ' must apply the nearest sheet once')
        fixed = linear(capture('nearest-fixed', depth_layers=(-.1, .1), nearest_depth=True,
                               fixed=True, mirror=True, **options))
        transparent = linear(capture('nearest-invisible', alpha=0, depth_layers=(-.1, .1), nearest_depth=True, **options))
        wrong = linear(capture('nearest-wrong-receiver', rear_class='face', receiver_filter='eye',
                               depth_layers=(-.1, .1), nearest_depth=True))
        alpha_cutout = linear(capture('nearest-alpha-cutout', depth_layers=(-.1, .1), nearest_depth=True,
                                      layer_coverage=(True, False), **options))
        msaa_one = linear(capture('nearest-msaa-single', depth_layers=(.1,), nearest_msaa=True, **options))
        msaa_two = linear(capture('nearest-msaa-overlap', depth_layers=(-.1, .1), nearest_depth=True,
                                  nearest_msaa=True, **options))
        for label, actual, expected in (('fixed', fixed, single), ('zeroCoverage', transparent, hidden),
                                        ('wrongReceiver', wrong, hidden), ('zeroCoverageInFront', alpha_cutout, single),
                                        ('multisample', msaa_two, msaa_one)):
            error = float(np.abs(actual - expected).max())
            metrics[label] = error
            if error > .008:
                failures.append(label + ' must retain its expected coverage')
        finish()
        assert not failures, failures
        return

    if receiver_msaa_only:
        # A straight edge at x=64.5 covers exactly two of the standard four
        # sample positions. Its opaque backing has the same colour but a
        # different material class, so class selection alone sets the result.
        for receiver in ('face', 'eye'):
            hidden = capture(receiver+'-unfiltered-hidden', visible=False, multiply=False, rear_class=receiver)
            full = capture(receiver+'-unfiltered', rear_class=receiver)
            actual = capture(receiver+'-filtered', rear_class=receiver, receiver_filter=receiver)
            wrong = capture(receiver+'-wrong-filter', rear_class=receiver, receiver_filter='eye' if receiver=='face' else 'face')
            disjoint = capture(receiver+'-disjoint', rear_class=receiver, receiver_filter=receiver, split_overlay=True)
            disjoint_control = capture(receiver+'-disjoint-unfiltered', rear_class=receiver, split_overlay=True)
            columns = [8, 10, 12]
            source = linear(hidden[:, columns])
            dark = linear(full[:, columns])
            assert np.abs(dark - source*tint).max() < .008, receiver
            expected = dark + (source-dark)*np.array([0, .5, 1])[None, :, None]
            error = float(np.abs(linear(actual[:, columns])-expected).max())
            wrong_error = float(np.abs(linear(wrong[:, columns])-source).max())
            disjoint_error = float(np.abs(linear(disjoint)-linear(hidden)).max())
            split_expected = (dark[:, 1]+source[:, 1])*.5
            assert np.abs(linear(disjoint_control[:, 10])-split_expected).max() < .008, receiver
            metrics[receiver] = {'edgeError': error, 'wrongClassError': wrong_error,
                'disjointError': disjoint_error,
                'comparisonColumns': columns, 'edgeRGB': actual[10, 10].tolist(),
                'edgeExpectedLinear': expected[10, 1].tolist()}
            if max(error, wrong_error, disjoint_error) >= .008:
                failures.append(receiver+' filter must affect exactly the covered samples of its class')
        finish()
        assert not failures, failures
        return

    # The receiver captures the real transfer function and its quantization.
    baseline = capture('hidden', visible=False, multiply=False)
    destination = linear(baseline)
    baseline_error = float(np.abs(destination - np.array([.64, .36, .16])).max())
    metrics['receiverLinearMaximumError'] = baseline_error
    assert baseline_error < .008, 'receiver baseline is absent or its transfer function changed'
    if legacy_alpha_red:
        # This mode uses only the existing ordinary-alpha profile. Its red
        # result must come from the formula, never from a missing feature bit.
        pixels = capture('legacy-alpha-red', .5, multiply=False)
        error = float(np.abs(linear(pixels) - destination * (.5 + tint * .5)).max())
        metrics['legacyAlphaMultiplyLinearMaximumError'] = error
        red_observed = error > .008
        failures.append('ordinary alpha violates multiply composition' if red_observed
                        else 'legacy red fixture did not distinguish the blend formulas')
        finish(expectedRedObserved=red_observed)
        raise AssertionError(failures)
    captures = {
        'zero': (capture('zero', 0), 0),
        'half': (capture('half', .5), .5),
        'full': (capture('full'), 1),
        'node-zero': (capture('node-zero', opacity=0), 0),
        'node-half': (capture('node-half', opacity=.5), .5),
        'combined-alpha': (capture('combined-alpha', .5, opacity=.5, texture_alpha=True), .25 * 128 / 255),
        'coplanar': (capture('coplanar', coplanar=True), 1),
        'mirror': (capture('mirror', mirror=True), 1),
        'double-back': (capture('double-back', reverse=True, double=True), 1)}
    for name, (pixels, alpha) in captures.items():
        expected = destination * (1 - alpha + tint * alpha)
        error = float(np.abs(linear(pixels) - expected).max())
        metrics[name + 'LinearMaximumError'] = error
        if error > .008:
            failures.append(name + ' violates linear multiply composition')
    alpha_pixels = capture('alpha-over', .5, multiply=False)
    error = float(np.abs(linear(alpha_pixels) - (destination * .5 + tint * .5)).max())
    metrics['alphaOverLinearMaximumError'] = error
    if error > .008:
        failures.append('ordinary alpha blending changed')
    for name, options in [('depth-hidden', {'behind': True}), ('culled-back', {'reverse': True})]:
        pixels = capture(name, **options)
        error = int(np.abs(pixels - baseline).max())
        metrics[name + 'MaximumDifference'] = error
        if error > 1:
            failures.append(name + ' must preserve the receiver')
    fixed = capture('fixed', fixed=True)
    error = int(np.abs(fixed - captures['full'][0]).max())
    metrics['fallbackMaximumDifference'] = error
    if error > 1:
        failures.append('fixed descriptors and CPU skinning must match')
    eye = capture('eye-receiver', rear_class='eye', receiver_filter='eye', coverage_scale=.5)
    error = float(np.abs(linear(eye) - destination * (.5 + tint * .5)).max())
    metrics['eyeReceiverLinearMaximumError'] = error
    if error > .008:
        failures.append('eye receiver must apply the authored coverage scale')
    for name, options in [('non-eye-receiver', {}),
                          ('eye-receiver-occluded', {'rear_class': 'eye', 'behind': True})]:
        pixels = capture(name, receiver_filter='eye', **options)
        error = int(np.abs(pixels - baseline).max())
        metrics[name + 'MaximumDifference'] = error
        if error > 1:
            failures.append(name + ' must preserve the receiver')
    face = capture('face-receiver', rear_class='face', receiver_filter='face', coverage_scale=.5)
    face_fixed = capture('face-receiver-fixed', rear_class='face', receiver_filter='face', coverage_scale=.5, fixed=True)
    for name, pixels in [('faceReceiver', face), ('faceReceiverFixed', face_fixed)]:
        error = float(np.abs(linear(pixels) - destination * (.5 + tint * .5)).max())
        metrics[name + 'LinearMaximumError'] = error
        if error > .008:
            failures.append(name + ' must apply the authored coverage scale')
    for rear_class, receiver_filter, behind in [('eye','face',False), ('generic','face',False),
                                                  ('face','eye',False), ('face','face',True)]:
        name = f'{rear_class}-under-{receiver_filter}-' + ('occluded' if behind else 'control')
        pixels = capture(name, rear_class=rear_class, receiver_filter=receiver_filter, behind=behind)
        error = int(np.abs(pixels - baseline).max())
        metrics[name + 'MaximumDifference'] = error
        if error > 1:
            failures.append(name + ' must preserve the receiver')
    beauty_hidden = capture('beauty-hidden', visible=False, multiply=False,
                            isolation='beauty', lighting=True)
    beauty_light_off = capture('beauty-light-off', visible=False, multiply=False,
                               isolation='beauty', lighting=True, light_enabled=False)
    beauty_destination = linear(beauty_hidden)
    response = float(np.abs(beauty_destination - linear(beauty_light_off)).max())
    metrics['beautyDirectLightResponse'] = response
    metrics['beautyReceiverLinearRange'] = [float(beauty_destination.min()), float(beauty_destination.max())]
    assert response > .005, 'Beauty receiver must respond to the actual scene light'
    assert beauty_destination.min() > .005 and beauty_destination.max() < .95, 'Beauty receiver is dark or clipped'
    beauty_full = capture('beauty-full', isolation='beauty', lighting=True)
    error = float(np.abs(linear(beauty_full) - beauty_destination * tint).max())
    metrics['beautyLinearMaximumError'] = error
    if error > .008:
        failures.append('Beauty multiply must use the unlit tint after GI and reflection evaluation')
    # Generic materials outside scene lighting have nonzero normal participation.
    # An opaque sloped control proves each diagnostic can distinguish the card.
    for isolation, prefix in [('world-normal', 'normals'), ('depth', 'depth-attachment')]:
        options = {'isolation': isolation, 'material_class': 'generic', 'scene_lighting': False}
        hidden = capture(prefix + '-hidden', visible=False, multiply=False, **options)
        control = capture(prefix + '-opaque-control', multiply=False, opaque=True, **options)
        control_response = int(np.abs(hidden - control).max())
        metrics[prefix + 'OpaqueControlResponse'] = control_response
        assert control_response > 8, prefix + ' fixture cannot distinguish the nearer sloped card'
        if isolation == 'world-normal':
            error = float(np.abs(linear(hidden) - np.array([.5, .5, 1])).max())
            metrics['normalBaselineLinearMaximumError'] = error
            assert error < .008, 'receiver normal baseline is hidden or invalid'
        else:
            # The plane lies four metres from a .1-to-20 metre perspective lens.
            depth = 20 / 19.9 - (20 * .1 / 19.9) / 4
            expected = 1 - depth ** 32
            error = float(np.abs(linear(hidden) - expected).max())
            metrics['depthBaselineLinearMaximumError'] = error
            assert error < .008, 'receiver depth baseline is hidden or invalid'
        overlay = capture(prefix + '-overlay', **options)
        error = int(np.abs(hidden - overlay).max())
        metrics[prefix + 'MaximumDifference'] = error
        if error > 1:
            failures.append(prefix + ' multiply must preserve the receiver attachment')
    chain.finish(root, [item['name'] for item in records])
    finish(**({'evidence': evidence_rows} if chain.enabled else {}))
    assert not failures, failures


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable', required=True, type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--legacy-alpha-red', action='store_true',
        help='Save an expected formula failure using only ordinary alpha blending; exits nonzero.')
    parser.add_argument('--expected-validation', choices=('any','enabled','disabled'), default='any')
    parser.add_argument('--receiver-msaa-only', action='store_true')
    parser.add_argument('--nearest-depth-only', action='store_true')
    parser.add_argument('--stage-count', type=int, default=0)
    args = parser.parse_args()
    if args.stage_count and not args.output:
        parser.error('--stage-count requires --output')
    if os.getenv('AZURE_COMPOSITE_OUTPUT'):
        if args.output or args.stage_count or not os.getenv('AZURE_CAPTURE_PREFIX'):
            parser.error('A retained output directory requires a pinned final replay')
        args.output = Path(os.environ['AZURE_COMPOSITE_OUTPUT'])
    if args.output:
        try:
            run(args.executable, args.output.resolve(), legacy_alpha_red=args.legacy_alpha_red,
                expected_validation=args.expected_validation, receiver_msaa_only=args.receiver_msaa_only,
                nearest_depth_only=args.nearest_depth_only, stage_count=args.stage_count)
        except PrefixComplete:
            if not args.stage_count:
                raise
    else:
        runs = engine_paths.ROOT / 'build/runs'
        runs.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='material-composite-', dir=runs) as temporary:
            run(args.executable, Path(temporary) / 'capture', legacy_alpha_red=args.legacy_alpha_red,
                expected_validation=args.expected_validation, receiver_msaa_only=args.receiver_msaa_only,
                nearest_depth_only=args.nearest_depth_only)
