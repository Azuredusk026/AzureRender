"""Replay original two-layer skinned hair under an animated camera and key light."""

import engine_paths
import argparse
import base64
import json
from pathlib import Path
import shutil
import subprocess

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from create_visibility_fixture import component, surface
from test_skinned_blend_depth_gpu import SIZE, TIMES, TRANSLATIONS, digest, linear, load_case, write_json


SOURCE = engine_paths.ROOT / 'assets_public/third_person'
FPS, FRAMES, FOV, RADIUS, CENTER_Y = 60, 80, 55, 2.7, .13
EXPOSURE, DIAGNOSTIC_EXPOSURE = 0, -2
# Frame, camera azimuth, look-away yaw, light tilt, light azimuth.
KEYS = ((0, -23, 0, -20, 36), (12, -15, 0, -8, 20), (24, 2, 0, 13, -10),
        (36, 24, 0, 23, -34), (42, 26, 0, 12, -26), (48, 26, 86, 12, -26),
        (53, 26, 86, 12, -26), (59, 26, 0, 12, -26), (67, 5, 0, -22, 5),
        (75, -23, 0, -20, 36), (79, -23, 0, -20, 36))
ROUTE = np.column_stack([np.interp(np.arange(FRAMES), np.array(KEYS)[:, 0], values)
                         for values in np.array(KEYS)[:, 1:].T])
# Left, right, bottom, top, bind-space Z, moving-joint weight.
CARDS = ((-.62, .23, .12, .72, .16, .75), (-.20, .66, -.02, .56, -.05, .35),
         (-.68, -.28, -.40, -.02, -.11, 0), (.25, .65, -.46, -.08, -.11, 0))
CASTER = (-.11, .23, .21, .48, .66, 0)
STRAND_SHIFTS = (.24, -.24)
CASES = {
    'beauty': 'none', 'off': 'none', 'swap': 'none', 'shadow': 'none',
    'kk': 'hair-kk', 'kk-swap': 'hair-kk', 'kk-shadow': 'hair-kk',
    'visibility': 'shadow-visibility', 'visibility-clear': 'shadow-visibility',
}


def hair_asset(path, case):
    model = json.loads((SOURCE / 'material_fixture.gltf').read_bytes())
    payload = bytearray()
    model.update(accessors=[], bufferViews=[], meshes=[dict(primitives=[])],
                 images=[dict(uri='fixture_hair_data.png')], textures=[dict(source=0)])
    model['asset'].update(generator='AzureRender original layered hair fixture', extras={'license': 'CC0-1.0'})
    shutil.copyfile(SOURCE / 'fixture_hair_data.png', path.parent / 'fixture_hair_data.png')
    original = model['materials']

    def append(values, kind, *, indices=False, bounds=False):
        data = np.asarray(values, dtype='<u2' if indices else '<f4')
        payload.extend(bytes(-len(payload) % 4))
        view = len(model['bufferViews'])
        model['bufferViews'].append(dict(buffer=0, byteOffset=len(payload), byteLength=data.nbytes))
        payload.extend(data.tobytes())
        accessor = dict(bufferView=view, componentType=5123 if indices else 5126, count=len(data), type=kind)
        if bounds:
            accessor.update(min=np.atleast_1d(data.min(axis=0)).tolist(), max=np.atleast_1d(data.max(axis=0)).tolist())
        model['accessors'].append(accessor)
        return len(model['accessors']) - 1

    def card(rect, index):
        left, right, low, high, z, weight = rect
        tangent = (0, 1, 0, 1) if index < 2 and case in ('swap', 'kk-swap') else (1, 0, 0, 1)
        attributes = dict(
            POSITION=append([(left, low, z), (right, low, z), (right, high, z), (left, high, z)], 'VEC3', bounds=True),
            NORMAL=append([(0, 0, 1)] * 4, 'VEC3'), TANGENT=append([tangent] * 4, 'VEC4'),
            TEXCOORD_0=append([(0, 0), (1, 0), (1, 1), (0, 1)], 'VEC2'),
            JOINTS_0=append([(0, 1, 0, 0)] * 4, 'VEC4', indices=True),
            WEIGHTS_0=append([(1 - weight, weight, 0, 0)] * 4, 'VEC4'))
        return dict(attributes=attributes, indices=append([0, 1, 2, 0, 2, 3], 'SCALAR', indices=True),
                    material=index)

    def hair(index, name, color):
        old = original[2]['extras']['azureRenderMaterial']
        profile = dict(old, schemaVersion=2, styleParameters=[0, 0, 0, 0],
                       featureParameters=[0, 1, 0, 1])
        profile['hair'] = dict(power=200, strength=0 if case == 'off' else .66, rampRow=4,
            strandShift=STRAND_SHIFTS[index], upperLimit=4, dataTexture=0)
        return dict(name=name, extras=dict(azureRenderMaterial=profile),
                    pbrMetallicRoughness=dict(baseColorFactor=[*color, 1], roughnessFactor=.76, metallicFactor=0))

    def comparison(name, workflow, color):
        return dict(name=name, extras=dict(azureRenderMaterial=dict(schemaVersion=2,
                        **{'class': workflow}, features=[], styleParameters=[0, 0, 0, 0])),
                    pbrMetallicRoughness=dict(baseColorFactor=color, roughnessFactor=.82, metallicFactor=0))

    model['materials'] = [hair(0, 'Copper upper hair', [.36, .075, .025]),
                          hair(1, 'Indigo lower hair', [.10, .045, .31]),
                          comparison('Skin witness', 'skin', original[1]['pbrMetallicRoughness']['baseColorFactor']),
                          comparison('Fabric witness', 'fabric', original[0]['pbrMetallicRoughness']['baseColorFactor'])]
    model['meshes'][0]['primitives'] = [card(rect, index) for index, rect in enumerate(CARDS)]
    times = append(TIMES, 'SCALAR', bounds=True)
    moves = append([(x * .55, 0, 0) for x in TRANSLATIONS], 'VEC3')
    model['animations'] = [dict(name='hair sway', samplers=[dict(input=times, output=moves, interpolation='LINEAR')],
                                channels=[dict(sampler=0, target=dict(node=1, path='translation'))])]
    model['buffers'] = [dict(byteLength=len(payload),
                             uri='data:application/octet-stream;base64,' + base64.b64encode(payload).decode())]
    write_json(path, model)


def route_script(which):
    values = ',\n'.join('    {' + ', '.join(f'{v:.9f}' for v in pose) + '}' for pose in ROUTE)
    if which == 'camera':
        action = ("    local angle = math.rad(pose[1])\n"
                  f"    self:set('azure.transform', 'translation', {{{RADIUS} * math.sin(angle), {CENTER_Y}, {RADIUS} * math.cos(angle)}})\n"
                  "    self:set('azure.transform', 'rotation', {0, pose[1] + pose[2], 0})\n")
    else:
        action = "    self:set('azure.transform', 'rotation', {pose[3], pose[4], 0})\n"
    return (f'local poses = {{\n{values}\n}}\nlocal step = 1\n'
            'function update(dt)\n    step = math.min(step + 1, #poses)\n    local pose = poses[step]\n'
            + action + 'end\n')


def create_scene(folder, case):
    assets = folder / 'assets'
    assets.mkdir(parents=True, exist_ok=False)
    hair_asset(assets / 'hair.gltf', case)

    def scripted(node, translation, rotation):
        (assets / f'{node}.lua').write_text(route_script(node), encoding='utf-8')
        return {'azure.transform': component('azure.transform', dict(translation=translation, rotation=rotation)),
                'azure.script': component('azure.script', dict(asset=f'assets:/{node}.lua', enabled=True))}

    azimuth, _, tilt, light_yaw = ROUTE[0]
    angle = np.radians(azimuth)
    camera = scripted('camera', [RADIUS * np.sin(angle), CENTER_Y, RADIUS * np.cos(angle)], [0, azimuth, 0])
    camera['azure.camera'] = dict(type='azure.camera', version=2,
        data=dict(enabled=True, priority=1, fieldOfView=FOV, nearPlane=.1, farPlane=20))
    key = scripted('key', [0, 0, 0], [tilt, light_yaw, 0])
    nodes = [dict(id='rig', resourceId='rig'), dict(id='camera', components=camera), dict(id='key', components=key)]
    resources = [dict(id='rig', asset='assets:/hair.gltf')]
    if case in ('shadow', 'kk-shadow', 'visibility'):
        surface(assets / 'caster.gltf', double_sided=True)
        left, right, low, high, z, _ = CASTER
        resources.append(dict(id='caster', asset='assets:/caster.gltf'))
        nodes.append(dict(id='caster', resourceId='caster', components={'azure.transform':
            component('azure.transform', dict(translation=[(left + right) / 2, (low + high) / 2, z],
                                              scale=[right - left, high - low, 1]))}))
    write_json(assets / 'scene.azurelevel', dict(schemaVersion=1, id='layered-hair', sceneType='character',
        resources=resources, nodes=nodes, lights=[dict(id='hair-key', nodeId='key', intensity=.9, radius=.001,
            color=[1, 1, 1], shape=dict(type='directional', direction=[0, 0, -1]))],
        renderSettings=dict(schemaVersion=20, sceneLighting=True, skyIntensity=0, platform=False,
            background=False, stylized=False, silhouetteOutline=False, innerOutline=False,
            bloomEnabled=False, antiAliasing=0, exposure=EXPOSURE, toneMapping=False, contrast=1, saturation=1,
            shadowDistance=20, shadowRadius=1)))
    project = folder / 'fixture.azureproject'
    write_json(project, dict(schemaVersion=1, id='layered-hair', name='Original layered hair',
        mounts=[dict(name='assets', path='assets')], startupScene='assets:/scene.azurelevel'))
    return project


def capture(player, project, isolation):
    folder = project.parent
    command = [str(player), '--project', str(project), '--width', str(SIZE), '--height', str(SIZE),
        '--capture-dir', str(folder / 'frames'), '--capture-frames', str(FRAMES), '--capture-fps', str(FPS),
        '--fixed-frame-step', '--qa-camera', 'scene', '--qa-light', 'scene', '--qa-animation',
        '--runtime-report', str(folder / 'runtime.json')]
    if isolation != 'none':
        command += ['--qa-isolation', isolation]
    if isolation == 'hair-kk':
        command += ['--qa-exposure', str(DIAGNOSTIC_EXPOSURE)]
    write_json(folder / 'command.json', command)
    print(folder.name, flush=True)
    with (folder / 'player.log').open('wb') as log:
        subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)


def normalize(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-10)


def geometry(index):
    azimuth, offset, tilt, light_yaw = np.radians(ROUTE[max(index - 1, 0)])
    yaw = azimuth + offset
    origin = np.array([RADIUS * np.sin(azimuth), CENTER_Y, RADIUS * np.cos(azimuth)])
    forward = np.array([-np.sin(yaw), 0, -np.cos(yaw)])
    right = np.array([np.cos(yaw), 0, -np.sin(yaw)])
    axis = ((np.arange(SIZE) + .5) / SIZE * 2 - 1) * np.tan(np.radians(FOV) / 2)
    rays = forward + axis[np.newaxis, :, np.newaxis] * right
    rays = rays - axis[:, np.newaxis, np.newaxis] * np.array([0, 1, 0])
    # Scene transforms apply Rx * Ry to the direction toward the source.
    light = np.array([np.sin(light_yaw), np.sin(tilt) * np.cos(light_yaw), np.cos(tilt) * np.cos(light_yaw)])
    displacement = np.interp(index / FPS, TIMES, TRANSLATIONS) * .55
    return origin, rays, light, displacement


def hit(rect, origin, rays, displacement):
    left, right, low, high, z, weight = rect
    t = np.divide(z - origin[2], rays[..., 2], out=np.full(rays.shape[:2], -1.),
                  where=np.abs(rays[..., 2]) > 1e-9)
    point = origin + rays * t[..., np.newaxis]
    x = point[..., 0] - weight * displacement
    y = point[..., 1]
    return np.where((t > .1) & (t < 20) & (left <= x) & (x <= right) & (low <= y) & (y <= high), t, np.inf), point


def stencil(mask, radius):
    kernel = ImageFilter.MaxFilter if radius > 0 else ImageFilter.MinFilter
    return np.asarray(Image.fromarray(mask.astype(np.uint8)).filter(kernel(2 * abs(radius) + 1))) > 0


def lobe_guide(rays, light, layer, swapped):
    # Both authored cards face +Z. The shader's strand axis is the bitangent;
    # swapping the tangent rotates that axis by ninety degrees.
    bitangent = np.array([-1, 0, 0]) if swapped else np.array([0, 1, 0])
    h = normalize(light - normalize(rays))
    primary = normalize(bitangent + np.array([0, 0, .0006]))
    secondary = normalize(bitangent + np.array([0, 0, STRAND_SHIFTS[layer]]))
    p = np.maximum(1 - np.einsum('...i,i->...', h, primary) ** 2, 0) ** 40
    s = np.maximum(1 - np.einsum('...i,i->...', h, secondary) ** 2, 0) ** 19
    return np.maximum(p, s * .36)


def check_inputs(output, source):
    assets = {name: output / name / 'assets' for name in CASES}
    for filename in ('camera.lua', 'key.lua', 'fixture_hair_data.png'):
        assert len({digest(folder / filename) for folder in assets.values()}) == 1, filename
    assert digest(assets['beauty'] / 'fixture_hair_data.png') == source['dataTextureSha256']
    models = {name: json.loads((folder / 'hair.gltf').read_bytes()) for name, folder in assets.items()}
    assert models['beauty'] == models['kk'] == models['shadow'] == models['kk-shadow'] == models['visibility']
    assert models['visibility-clear'] == models['beauty'] and models['swap'] == models['kk-swap']
    off = models['off']
    for material in off['materials'][:2]:
        hair = material['extras']['azureRenderMaterial']['hair']
        assert hair['strength'] == 0
        hair['strength'] = .66
    assert off == models['beauty']
    reference = base64.b64decode(models['beauty']['buffers'][0]['uri'].split(',', 1)[1])
    swapped = bytearray(base64.b64decode(models['swap']['buffers'][0]['uri'].split(',', 1)[1]))
    for primitive in models['swap']['meshes'][0]['primitives'][:2]:
        index = primitive['attributes']['TANGENT']
        view = models['swap']['bufferViews'][models['swap']['accessors'][index]['bufferView']]
        offset, length = view['byteOffset'], view['byteLength']
        assert np.array_equal(np.frombuffer(swapped[offset:offset + length], '<f4').reshape(-1, 4),
                              np.tile([0, 1, 0, 1], (4, 1)))
        swapped[offset:offset + length] = reference[offset:offset + length]
    assert swapped == reference
    models['swap']['buffers'] = models['beauty']['buffers']
    assert models['swap'] == models['beauty']
    clear = json.loads((assets['beauty'] / 'scene.azurelevel').read_bytes())
    level = json.loads((assets['shadow'] / 'scene.azurelevel').read_bytes())
    assert level['nodes'].pop()['id'] == level['resources'].pop()['id'] == 'caster'
    assert clear == level


def measure(images, output):
    rows = []
    for i in range(FRAMES):
        origin, rays, light, shift = geometry(i)
        hits = [hit(card, origin, rays, shift) for card in (*CARDS, CASTER)]
        depths = np.stack([value[0] for value in hits])
        owner = depths[:4].argmin(0)
        exists = np.isfinite(depths[:4]).any(0)
        masks = [(owner == k) & exists for k in range(4)]
        stable = [stencil(mask, -2) for mask in masks]
        outside = ~stencil(masks[0] | masks[1], 2)
        beauty, off, swap = (images[name][i] for name in ('beauty', 'off', 'swap'))
        delta = np.max(np.abs(beauty - off), axis=2)
        assert not (delta[outside] > 1).any(), (i, 'hair outside cards')
        skin_fabric = [int(delta[mask].max(initial=0)) for mask in stable[2:]]
        assert max(skin_fabric) <= 1, (i, 'skin or cloth changed when hair strength was zero')
        assert np.max(np.abs(beauty - swap), axis=2)[outside].max(initial=0) <= 1, (i, 'swapped tangent outside hair')
        kk, swapped, in_shadow = [linear(images[name][i]).mean(2) for name in ('kk', 'kk-swap', 'kk-shadow')]
        visible, clear = [linear(images[name][i]).mean(2) for name in ('visibility', 'visibility-clear')]
        assert np.abs(kk - swapped)[outside].max(initial=0) <= .002, (i, 'isolation escaped')
        assert all(kk[mask].max(initial=0) <= .002 for mask in stable[2:]), (i, 'non-hair isolation')
        assert np.max(images['kk'][i]) < 250 and np.max(images['kk-swap'][i]) < 250, (i, 'clipped diagnostic exposure')
        clean_caster = ~stencil(np.isfinite(depths[4]), 2)
        layers = []
        maps = np.zeros((SIZE, SIZE, 3), dtype=np.uint8)
        for k in range(2):
            roi = stable[k]
            edge = masks[k] & ~roi
            guide = lobe_guide(rays, light, k, False)
            swapped_guide = lobe_guide(rays, light, k, True)
            changed = roi & (np.abs(guide - swapped_guide) > .34) & (np.abs(kk - swapped) > .007)
            correct = changed & ((guide > swapped_guide) == (kk > swapped))
            sample = roi & (kk > .015)
            weights = kk[sample]
            center = None if not weights.size else [float(np.average(axis, weights=weights))
                                                       for axis in np.nonzero(sample)[::-1]]
            points = hits[k][1]
            left, right, low, high, _, weight = CARDS[k]
            uv_center = None
            if weights.size:
                u = (points[..., 0] - weight * shift - left) / (right - left)
                v = (points[..., 1] - low) / (high - low)
                uv_center = [float(np.average(axis[sample], weights=weights)) for axis in (u, v)]
            projected = points + ((CASTER[4] - points[..., 2]) / light[2])[..., np.newaxis] * light
            shadow_geom = ((projected[..., 0] > CASTER[0] + .045) & (projected[..., 0] < CASTER[1] - .045)
                           & (projected[..., 1] > CASTER[2] + .045) & (projected[..., 1] < CASTER[3] - .045))
            shadow_test = roi & clean_caster & shadow_geom & (clear > .8) & (kk > .025)
            shadow_pass = shadow_test & (visible < .25) & (in_shadow < kk * .30)
            deep_shadow = shadow_test & (visible < .05)
            leak_ratio = float((in_shadow[deep_shadow] / kk[deep_shadow]).max(initial=0))
            assert leak_ratio <= .15, (i, k, 'highlight in a deep shadow', leak_ratio)
            lit_control = roi & clean_caster & (clear > .99) & (visible > .99) & (kk > .025)
            lit_difference = float(np.max(np.abs(kk[lit_control] - in_shadow[lit_control]), initial=0))
            assert lit_difference <= .009, (i, k, 'highlight changed outside shadow', lit_difference)
            maps[masks[k]] = (75, 44, 32) if k == 0 else (44, 57, 87)
            maps[sample] = (237, 165, 62) if k == 0 else (142, 137, 249)
            maps[shadow_pass] = (26, 139, 110)
            layers.append(dict(visiblePixels=int(masks[k].sum()), brightPixels=int(sample.sum()), centroid=center,
                cardCentroid=uv_center,
                edgePixels=int(edge.sum()), brightEdgePixels=int((edge & (kk > .015)).sum()),
                maxLinear=float(kk[roi].max(initial=0)), maxSwappedLinear=float(swapped[roi].max(initial=0)),
                axisSamples=int(changed.sum()), axisAgreement=int(correct.sum()), shadowSamples=int(shadow_test.sum()),
                shadowAgreement=int(shadow_pass.sum()), deepShadowSamples=int(deep_shadow.sum()),
                deepShadowMaxRatio=leak_ratio, litControlError=lit_difference,
                hairBeautyChangedPixels=int((roi & (delta > 2)).sum())))
        Image.fromarray(maps).save(output / f'track_{i:06}.png')
        rows.append(dict(frame=i, camera=origin.tolist(), light=light.tolist(),
                         routeAngles=ROUTE[max(i - 1, 0)].tolist(), jointX=float(shift),
                         skinFabricMaxByte=skin_fabric, layers=layers))
    for k in range(2):
        layer = [row['layers'][k] for row in rows]
        assert max(x['hairBeautyChangedPixels'] for x in layer) > 140, (k, 'beauty contribution')
        count = sum(x['axisSamples'] for x in layer)
        agree = sum(x['axisAgreement'] for x in layer)
        assert count > 500 and agree / count >= .85, (k, 'geometric tangent exchange', count, agree)
        count = sum(x['shadowSamples'] for x in layer)
        agree = sum(x['shadowAgreement'] for x in layer)
        assert count > 40 and agree / count >= .85, (k, 'direct shadow', count, agree)
        centers = [x['centroid'] for x in layer if x['brightPixels'] >= 12]
        assert len(centers) > 20 and np.ptp(np.asarray(centers), axis=0).max() > 12, (k, 'highlight trajectory')
        uv_centers = [x['cardCentroid'] for x in layer[5:43] if x['brightPixels'] >= 40]
        assert len(uv_centers) > 12 and np.ptp(np.asarray(uv_centers), axis=0).max() > .08, (k, 'card-local trajectory')
        assert all(row['layers'][k]['visiblePixels'] == row['layers'][k]['brightPixels'] == 0 for row in rows[50:54])
        assert rows[63]['layers'][k]['visiblePixels'] > 300, (k, 'reentry')
        assert max(row['layers'][k]['brightPixels'] for row in rows[63:75]) > 12, (k, 'reentry highlight')
    for name in ('beauty', 'off', 'swap', 'shadow'):
        for frame in range(50, 54):
            image = images[name][frame]
            assert np.abs(image - image[0, 0]).max() <= 1, (name, frame, 'stale geometry after exit')
    for case in CASES:
        assert np.array_equal(images[case][0], images[case][-1]), (case, 'identical endpoint')
    return rows


def analyze(output):
    source = json.loads((output / 'input.json').read_bytes())
    check_inputs(output, source)
    images, fingerprints = {}, {}
    for case in CASES:
        folder = output / case
        images[case], fingerprints[case] = load_case(folder, source['player'], frames=FRAMES)
        runtime = json.loads((folder / 'runtime.json').read_bytes())
        assert runtime['activeScripts'] == 2 and runtime['fixedSteps'] == FRAMES - 1, case
        manifest = json.loads((folder / 'frames/capture_manifest.json').read_bytes())
        grade = manifest['gradeSettings']
        expected_ev = DIAGNOSTIC_EXPOSURE if CASES[case] == 'hair-kk' else 0
        assert grade['exposureEv'] == expected_ev and not grade['toneMappingEnabled'], case
        isolation = 'beauty' if CASES[case] == 'none' else CASES[case]
        assert manifest['qaIsolation'] == isolation and manifest['qaExposureEv'] == expected_ev, case
    rows = measure(images, output)
    cases = ('beauty', 'off', 'swap', 'shadow', 'kk', 'kk-swap', 'track')
    key = (0, 14, 26, 38, 51, 63, 79)
    sheet = Image.new('RGB', (len(cases) * SIZE, len(key) * (SIZE + 20)), (28, 31, 36))
    draw = ImageDraw.Draw(sheet)
    for row, i in enumerate(key):
        for column, name in enumerate(cases):
            x, y = column * SIZE, row * (SIZE + 20)
            draw.text((x + 5, y + 4), f'{i:02} {name}', fill='white')
            picture = Image.open(output / f'track_{i:06}.png') if name == 'track' else Image.fromarray(images[name][i].astype(np.uint8))
            with picture:
                sheet.paste(picture, (x, y + 20))
    sheet.save(output / 'comparison.png')
    write_json(output / 'report.json', dict(status='passed', size=SIZE, fps=FPS, exposure=EXPOSURE,
        hairIsolationExposure=DIAGNOSTIC_EXPOSURE, analysisSha256=digest(Path(__file__)),
        **source, frames=rows, captures=fingerprints))
    print(f'{len(CASES) * FRAMES} Player frames, {FRAMES} paired hair measurements', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--executable', type=Path)
    mode.add_argument('--analyze', action='store_true')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if args.analyze:
        analyze(output)
        return
    output.mkdir(parents=True, exist_ok=False)
    if args.executable:
        player = args.executable.resolve()
        pinned = digest(player)
        write_json(output / 'input.json', dict(player=str(player), playerSha256=pinned,
            scriptSha256=digest(Path(__file__)), rigSha256=digest(SOURCE / 'material_fixture.gltf'),
            dataTextureSha256=digest(SOURCE / 'fixture_hair_data.png')))
    for case, isolation in CASES.items():
        project = create_scene(output / case, case)
        if args.executable:
            capture(player, project, isolation)
    if args.executable:
        assert digest(player) == pinned
        analyze(output)


if __name__ == '__main__':
    main()
