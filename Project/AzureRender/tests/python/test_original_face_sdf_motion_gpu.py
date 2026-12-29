"""Replay an original symmetric Face SDF during head, light and camera motion."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import base64
import json
from pathlib import Path
import subprocess

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from create_visibility_fixture import component
from test_outline_projection_gpu import sphere
from test_skinned_blend_depth_gpu import SIZE, digest, linear, load_case, write_json


FPS, FRAMES, FOV, CAMERA_RADIUS = 60, 100, 49, 2.65
SPECULAR_EXPOSURE = 4
RADII = np.array([.57, .66, .34])
COLOR = np.array([.70, .59, .54])
RAMP_RED_LOW, RAMP_RED_HIGH, RAMP_GREEN = 36 / 255, 229 / 255, 82 / 255
SHADOW_EDGE = .69
# Frame, head yaw, directional-key yaw, its elevation, orbit-camera yaw.
KEYS = np.array([(0, 0, -72, 10, -18), (8, 0, -36, 12, -18),
                 (18, 0, -4, 8, -12), (24, 0, 4, 8, 3), (33, 0, 74, 10, 18),
                 (40, 16, 42, 18, 22), (48, 32, 32, 13, 9), (55, 27, 5, 10, -9),
                 (64, 12, 103, 18, -22), (72, -18, 135, 12, -13),
                 (80, -24, 49, -13, 2), (88, -12, -67, -12, 11),
                 (95, 0, -72, 10, -18), (99, 0, -72, 10, -18)])
ROUTE = np.column_stack([np.interp(np.arange(FRAMES), KEYS[:, 0], values) for values in KEYS[:, 1:].T])
CASES = dict(beauty='beauty', shade='direct-diffuse', spec='direct-specular',
             **{'spec-geometry': 'direct-specular', 'brow': 'brow-mask', 'brow-clear': 'brow-mask'})


def sdf_value(u, v):
    # Mirror-complementary signed distances across the vertical center line.
    # The V term curves the boundary while keeping the midline at U=.5.
    return .5 + (u - .5) * (.68 + .20 * (1 - (2 * v - 1) ** 2))


def write_maps(assets):
    coordinates = (np.arange(128) + .5) / 128
    u, v = np.meshgrid(coordinates, coordinates)
    distance = np.rint(sdf_value(u, v) * 255).astype(np.uint8)
    normal = np.rint((.5 + .22 * (u - .5)) * 255).astype(np.uint8)
    alpha = np.full_like(distance, 255)
    assert np.array_equal(distance, 255 - distance[:, ::-1])
    assert np.array_equal(normal, 255 - normal[:, ::-1])
    Image.fromarray(np.stack((distance, distance, normal, alpha), axis=-1)).save(assets / 'distance.png')
    Image.new('RGBA', (2, 2), (0, 0, 0, 255)).save(assets / 'face-mask.png')
    ramp = np.zeros((1, 256, 4), dtype=np.uint8)
    ramp[..., 0] = np.rint(np.linspace(36, 229, 256))
    ramp[..., 1] = 82
    ramp[..., 2] = np.rint(np.linspace(31, 96, 256))
    ramp[..., 3] = 255
    Image.fromarray(ramp).save(assets / 'face-ramp.png')


def make_head(path, exposed_brows):
    base, source, unit = sphere()
    index_accessor = base['accessors'][base['meshes'][0]['primitives'][0]['indices']]
    index_view = base['bufferViews'][index_accessor['bufferView']]
    indices = np.frombuffer(source[index_view['byteOffset']:], dtype='<u4')
    positions = np.asarray(unit) * RADII
    normal = np.asarray(unit) / RADII
    normal /= np.linalg.norm(normal, axis=1, keepdims=True)
    uv = np.column_stack((positions[:, 0] / (2 * RADII[0]) + .5, .5 - positions[:, 1] / (2 * RADII[1])))
    buffer = bytearray()
    model = dict(asset=dict(version='2.0', generator='AzureRender original face motion fixture',
                            extras=dict(license='CC0-1.0')),
                 scene=0, scenes=[dict(nodes=[0, 3])], accessors=[], bufferViews=[], meshes=[dict(primitives=[])],
                 nodes=[dict(name='FixtureRoot', children=[1]), dict(name='FaceHead', children=[2]),
                        dict(name='FixtureBrow'), dict(name='FixtureHeadMesh', mesh=0, skin=0)],
                 images=[dict(uri=image) for image in ('distance.png', 'face-mask.png', 'face-ramp.png')],
                 textures=[dict(source=i) for i in range(3)])

    def accessor(values, kind, integer=False, bounds=False):
        items = np.asarray(values, dtype='<u2' if integer else '<f4')
        buffer.extend(bytes(-len(buffer) % 4))
        view = len(model['bufferViews'])
        model['bufferViews'].append(dict(buffer=0, byteOffset=len(buffer), byteLength=items.nbytes))
        buffer.extend(items.tobytes())
        item = dict(bufferView=view, componentType=5123 if integer else 5126, count=len(items), type=kind)
        if bounds:
            item.update(min=np.atleast_1d(items.min(axis=0)).tolist(), max=np.atleast_1d(items.max(axis=0)).tolist())
        model['accessors'].append(item)
        return len(model['accessors']) - 1

    def primitive(points, normals, coordinates, triangles, material, joint):
        count = len(points)
        attributes = dict(POSITION=accessor(points, 'VEC3', bounds=True), NORMAL=accessor(normals, 'VEC3'),
            TEXCOORD_0=accessor(coordinates, 'VEC2'), JOINTS_0=accessor([(joint, 0, 0, 0)] * count, 'VEC4', integer=True),
            WEIGHTS_0=accessor([(1, 0, 0, 0)] * count, 'VEC4'))
        model['meshes'][0]['primitives'].append(dict(attributes=attributes, material=material,
            indices=accessor(triangles, 'SCALAR', integer=True)))

    primitive(positions, normal, uv, indices, 0, 1)
    for side in (-1, 1):
        points, triangles = [], []
        for k, x in enumerate(np.linspace(side * .24 - .105, side * .24 + .105, 17)):
            top = .27 + .033 * (1 - ((x - side * .24) / .105) ** 2)
            for y in (top - .044, top):
                z = RADII[2] * np.sqrt(1 - (x / RADII[0]) ** 2 - (y / RADII[1]) ** 2)
                points.append((x, y, z + (.030 if exposed_brows or side > 0 else -.055)))
            if k:
                p = 2 * k - 2
                triangles.extend((p, p + 2, p + 1, p + 1, p + 2, p + 3))
        primitive(points, [(0, 0, 1)] * len(points), [(0, 0)] * len(points), triangles, 1, 2)

    face = dict(schemaVersion=2, **{'class': 'face'}, features=['face-sdf-eligible'],
        styleParameters=[0, 0, 1, 0], faceSdf=dict(schemaVersion=2, texture=0, maskTexture=1,
            rampTexture=2, texCoord=0, headNode='FaceHead', headBasis=[1, 0, 0, 0, 1, 0, 0, 0, 1]))
    brow = dict(schemaVersion=2, **{'class': 'overlay'}, features=['overlay', 'brow-overlay'],
                styleParameters=[.0012, 0, 0, 0], featureParameters=[.001, 1, .02, 1])
    model['materials'] = [
        dict(name='Face', extras=dict(azureRenderMaterial=face),
             pbrMetallicRoughness=dict(baseColorFactor=[*COLOR, 1], metallicFactor=0, roughnessFactor=.48)),
        dict(name='Brow', alphaMode='BLEND', doubleSided=True, extras=dict(azureRenderMaterial=brow),
             pbrMetallicRoughness=dict(baseColorFactor=[.16, .05, .035, 1], metallicFactor=0, roughnessFactor=1)),
    ]
    half = np.radians(np.r_[ROUTE[:, 0], ROUTE[-1, 0]]) * .5
    rotations = np.column_stack((0 * half, np.sin(half), 0 * half, np.cos(half)))
    times = accessor(np.r_[np.arange(FRAMES) / FPS, 2.0], 'SCALAR', bounds=True)
    values = accessor(rotations, 'VEC4')
    model['animations'] = [dict(name='head turn', samplers=[dict(input=times, output=values, interpolation='LINEAR')],
        channels=[dict(sampler=0, target=dict(node=1, path='rotation'))])]
    model['skins'] = [dict(skeleton=0, joints=[0, 1, 2],
                           inverseBindMatrices=accessor([np.eye(4).flatten()] * 3, 'MAT4'))]
    model['buffers'] = [dict(byteLength=len(buffer), uri='data:application/octet-stream;base64,' + base64.b64encode(buffer).decode())]
    write_json(path, model)


def script(angles, statements):
    rows = ',\n'.join('    {' + ', '.join(f'{value:.9f}' for value in pose) + '}' for pose in angles)
    return f'local keys = {{\n{rows}\n}}\nlocal step = 1\nfunction update(dt)\n' + (
        '    step = math.min(step + 1, #keys)\n    local pose = keys[step]\n'
        + statements + 'end\n')


def create_scene(folder, route, case):
    assets = folder / 'assets'
    assets.mkdir(parents=True)
    write_maps(assets)
    make_head(assets / 'head.gltf', exposed_brows=case == 'brow-clear')
    _, key_yaw, key_tilt, orbit_yaw = ROUTE[0]
    azimuth = orbit_yaw if route == 'orbit' else 0
    radians = np.radians(azimuth)
    camera = {'azure.transform': component('azure.transform', dict(
        translation=[CAMERA_RADIUS * np.sin(radians), 0, CAMERA_RADIUS * np.cos(radians)], rotation=[0, azimuth, 0])),
        'azure.camera': dict(type='azure.camera', version=2,
            data=dict(enabled=True, priority=1, fieldOfView=FOV, nearPlane=.1, farPlane=20))}
    if route == 'orbit':
        (assets / 'camera.lua').write_text(script(ROUTE[:, 3:], '    local angle = math.rad(pose[1])\n'
            f"    self:set('azure.transform', 'translation', {{{CAMERA_RADIUS}*math.sin(angle), 0, {CAMERA_RADIUS}*math.cos(angle)}})\n"
            "    self:set('azure.transform', 'rotation', {0, pose[1], 0})\n"), encoding='utf-8')
        camera['azure.script'] = component('azure.script', dict(asset='assets:/camera.lua', enabled=True))
    (assets / 'key.lua').write_text(script(ROUTE[:, 1:3],
        "    self:set('azure.transform', 'rotation', {pose[2], pose[1], 0})\n"), encoding='utf-8')
    key = {'azure.transform': component('azure.transform', dict(rotation=[key_tilt, key_yaw, 0])),
           'azure.script': component('azure.script', dict(asset='assets:/key.lua', enabled=True))}
    write_json(assets / 'scene.azurelevel', dict(schemaVersion=1, id='face-sdf-motion', sceneType='character',
        resources=[dict(id='head', asset='assets:/head.gltf')],
        nodes=[dict(id='head', resourceId='head'), dict(id='camera', components=camera), dict(id='key', components=key)],
        lights=[dict(id='face-key', nodeId='key', intensity=.9, radius=.001,
                     color=[1, 1, 1], shape=dict(type='directional', direction=[0, 0, -1]))],
        renderSettings=dict(schemaVersion=20, sceneLighting=True, skyIntensity=0, platform=False,
            background=False, stylized=False, silhouetteOutline=False, innerOutline=False, faceSdf=case != 'spec-geometry',
            bloomEnabled=False, antiAliasing=0, exposure=0, toneMapping=False, contrast=1, saturation=1)))
    project = folder / 'fixture.azureproject'
    write_json(project, dict(schemaVersion=1, id='face-sdf-motion', name='Original face SDF motion',
        mounts=[dict(name='assets', path='assets')], startupScene='assets:/scene.azurelevel'))
    return project


def capture(player, project, case):
    folder = project.parent
    command = [str(player), '--project', str(project), '--width', str(SIZE), '--height', str(SIZE),
        '--capture-dir', str(folder / 'frames'), '--capture-frames', str(FRAMES), '--capture-fps', str(FPS),
        '--fixed-frame-step', '--qa-camera', 'scene', '--qa-light', 'scene', '--qa-animation',
        '--runtime-report', str(folder / 'runtime.json')]
    if CASES[case] != 'beauty':
        command += ['--qa-isolation', CASES[case]]
    if case == 'shade':
        # The ramp witness isolates SDF shading from the head's shadow map.
        command += ['--qa-effect', 'shadow', '--qa-effect-state', 'disabled']
    if CASES[case] == 'direct-specular':
        command += ['--qa-exposure', str(SPECULAR_EXPOSURE)]
    write_json(folder / 'command.json', command)
    print(f'{folder.parent.name}/{case}', flush=True)
    with (folder / 'player.log').open('wb') as log:
        subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)


def face_reference(index, route):
    head = np.radians(ROUTE[index, 0])
    yaw, elevation, orbit = np.radians(ROUTE[max(index - 1, 0), 1:])
    camera = orbit if route == 'orbit' else 0
    angle = camera - head
    normal = np.array([np.sin(angle), 0, np.cos(angle)])
    right = np.array([np.cos(angle), 0, -np.sin(angle)])
    origin = CAMERA_RADIUS * normal
    axis = ((np.arange(SIZE) + .5) / SIZE * 2 - 1) * np.tan(np.radians(FOV) / 2)
    ray = -normal + axis[np.newaxis, :, np.newaxis] * right
    ray = ray - axis[:, np.newaxis, np.newaxis] * np.array([0, 1, 0])
    scaled_origin, scaled_ray = origin / RADII, ray / RADII
    a = np.sum(scaled_ray ** 2, axis=2)
    b = np.sum(scaled_ray * scaled_origin, axis=2)
    discriminant = b * b - a * (np.dot(scaled_origin, scaled_origin) - 1)
    t = (-b - np.sqrt(np.maximum(discriminant, 0))) / a
    points = origin + t[..., np.newaxis] * ray
    u, v = points[..., 0] / (2 * RADII[0]) + .5, .5 - points[..., 1] / (2 * RADII[1])
    face = (discriminant > 0) & (t > 0) & (points[..., 2] > .10)
    # Scene rotation applies Rx * Ry to the light direction. Project to the
    # horizontal plane after transforming into the animated head basis.
    world = np.array([np.sin(yaw), np.sin(elevation) * np.cos(yaw), np.cos(elevation) * np.cos(yaw)])
    local = np.array([np.cos(head) * world[0] - np.sin(head) * world[2], world[1],
                      np.sin(head) * world[0] + np.cos(head) * world[2]])
    horizontal = local[[0, 2]] / np.linalg.norm(local[[0, 2]])
    back = np.clip(-np.dot(horizontal, normal[[0, 2]]), 0, 1) * np.clip(-horizontal[1], 0, 1)
    wrap = .5 * np.clip(horizontal[1] + .5 * back * (1 - horizontal[1] ** 2), -1, 1)
    threshold = np.clip(.5 - wrap, .001, .999)
    lower, upper = max(2 * threshold - 1, 0), min(2 * threshold, 1)
    distance = sdf_value(u if local[0] > 0 else 1 - u, v)
    x = np.clip((distance - lower) / (upper - lower), 0, 1)
    ramp = np.clip(np.abs(x * x * (3 - 2 * x) + wrap * np.ceil(wrap)), 0, 1)
    return ramp, face, u, v, local, angle


def observed_ramp(pixels):
    rgb = linear(pixels)
    red = rgb[..., 0] * (RAMP_GREEN * COLOR[1])
    green = np.maximum(rgb[..., 1] * COLOR[0], 1e-8)
    return np.clip((red / green - RAMP_RED_LOW) / (RAMP_RED_HIGH - RAMP_RED_LOW), 0, 1)


def measure(images, route, output):
    rows = []
    for index in range(FRAMES):
        target, face, u, v, light, angle = face_reference(index, route)
        # The tessellated head can retreat one pixel from the analytic
        # ellipsoid at grazing angles. The material is measured inside it.
        interior = np.asarray(Image.fromarray(face.astype(np.uint8)).filter(ImageFilter.MinFilter(3))) > 0
        roi = interior & (u > .13) & (u < .87) & (v > .44) & (v < .76)
        assert roi.sum() > 600
        actual = observed_ramp(images['shade'][index])
        error = np.abs(actual - target)
        p95 = float(np.quantile(error[roi], .95))
        assert p95 <= .035, (route, index, 'distance field response', p95)
        actual_shadow, predicted_shadow = actual < SHADOW_EDGE, target < SHADOW_EDGE
        confident = roi & (np.abs(target - SHADOW_EDGE) > .05)
        mismatch = int((confident & (actual_shadow != predicted_shadow)).sum())
        assert mismatch == 0, (route, index, 'unexpected shadow edge', mismatch)
        shadow = actual_shadow & roi
        expected = predicted_shadow & roi
        area_error = abs(int(expected.sum()) - int(shadow.sum())) / int(roi.sum())
        assert area_error <= .035, (route, index, 'shadow area', area_error)
        specular, geometry = images['spec'][index], images['spec-geometry'][index]
        spec_error = int(np.abs(specular - geometry)[roi].max(initial=0))
        assert spec_error <= 1, (route, index, 'SDF changed geometric highlight', spec_error)
        weight = linear(specular[roi]).mean(axis=1)
        spec_center = [float(np.average(axis[roi], weights=weight)) for axis in (u, v)] if weight.any() else None
        brow = images['brow'][index].min(axis=2) > 230
        clear = images['brow-clear'][index].min(axis=2) > 230
        # The head-space divide stays between the separated brow ribbons.
        right = u >= .5
        assert not (brow & ~right).any() and np.array_equal((clear & right), brow), (route, index, 'brow occlusion')
        assert brow.sum() > 24 and (clear & ~right).sum() > 24, (route, index, 'brow control')
        pixels = np.zeros((*roi.shape, 3), dtype=np.uint8)
        pixels[roi] = (137, 81, 58)
        pixels[shadow] = (46, 70, 124)
        pixels[brow] = (219, 197, 116)
        Image.fromarray(pixels).save(output / f'shadow_{index:06}.png')
        rows.append(dict(frame=index, headYaw=float(ROUTE[index, 0]), keyYaw=float(ROUTE[max(index - 1, 0), 1]),
            headSpaceLight=light.tolist(), relativeCameraYaw=float(np.degrees(angle)), roiPixels=int(roi.sum()),
            shadowLeft=int((shadow & (u < .5)).sum()), shadowRight=int((shadow & (u >= .5)).sum()),
            shadowMeanU=float(u[shadow].mean()) if shadow.any() else None,
            predictedMeanU=float(u[expected].mean()) if expected.any() else None,
            shadowAreaError=area_error, rampErrorP95=p95, wrongConfidentPixels=mismatch,
            directSpecularPeak=int(specular[roi].max()), directSpecularMaxByteDifference=spec_error,
            specularMeanUv=spec_center, visibleBrow=int(brow.sum()), blockedBrow=int((clear & ~right).sum())))
    assert rows[0]['shadowRight'] > rows[0]['shadowLeft'] + 50
    assert rows[33]['shadowLeft'] > rows[33]['shadowRight'] + 50
    assert all(row['shadowLeft'] + row['shadowRight'] == 0 for row in rows[20:25])
    for previous, current in zip(rows, rows[1:]):
        x0, _, z0 = previous['headSpaceLight']
        x1, _, z1 = current['headSpaceLight']
        if x0 * x1 <= 0 and min(z0, z1) > .85:
            assert all(row['shadowLeft'] + row['shadowRight'] == 0 for row in (previous, current)), (
                route, current['frame'], 'front-axis transition')
    assert max(row['directSpecularPeak'] for row in rows) >= 5
    for case in CASES:
        assert np.array_equal(images[case][0], images[case][-1]), (route, case, 'held endpoint')
    return rows


def compare(images, output):
    panels = ('beauty', 'shade', 'spec', 'brow', 'brow-clear', 'shadow')
    keys = (0, 17, 22, 33, 48, 63, 72, 89, FRAMES - 1)
    h = SIZE + 19
    sheet = Image.new('RGB', (len(panels) * SIZE, len(keys) * h), (28, 31, 36))
    labels = ImageDraw.Draw(sheet)
    for row, frame in enumerate(keys):
        for col, panel in enumerate(panels):
            x, y = col * SIZE, row * h
            labels.text((x + 5, y + 3), f'{frame:02}  {panel}', fill='white')
            photo = Image.open(output / f'shadow_{frame:06}.png') if panel == 'shadow' else Image.fromarray(
                images[panel][frame].astype(np.uint8))
            with photo:
                sheet.paste(photo, (x, y + 19))
    sheet.save(output / 'comparison.png')


def analyze(output):
    inputs = json.loads((output / 'input.json').read_bytes())
    report = dict(status='passed', fps=FPS, size=SIZE, exposure=0, specularExposure=SPECULAR_EXPOSURE,
                  analysisSha256=digest(Path(__file__)), **inputs, routes={})
    for name in ('distance.png', 'face-mask.png', 'face-ramp.png', 'key.lua'):
        values = {digest(output / route / case / 'assets' / name) for route in ('fixed', 'orbit') for case in CASES}
        assert len(values) == 1, name
    heads = {digest(output / route / case / 'assets/head.gltf') for route in ('fixed', 'orbit')
             for case in CASES if case != 'brow-clear'}
    assert len(heads) == 1
    for route in ('fixed', 'orbit'):
        route_output = output / route
        spec = json.loads((route_output / 'spec/assets/scene.azurelevel').read_bytes())
        spec_reference = json.loads((route_output / 'spec-geometry/assets/scene.azurelevel').read_bytes())
        assert spec_reference['renderSettings']['faceSdf'] is False
        spec_reference['renderSettings']['faceSdf'] = True
        assert spec == spec_reference
        images, fingerprints = {}, {}
        for case, isolation in CASES.items():
            folder = route_output / case
            images[case], fingerprints[case] = load_case(folder, inputs['player'], frames=FRAMES)
            manifest = json.loads((folder / 'frames/capture_manifest.json').read_bytes())
            runtime = json.loads((folder / 'runtime.json').read_bytes())
            assert runtime['activeScripts'] == (1 if route == 'fixed' else 2) and runtime['fixedSteps'] == FRAMES - 1
            exposure = SPECULAR_EXPOSURE if isolation == 'direct-specular' else 0
            assert manifest['qaIsolation'] == isolation and manifest['gradeSettings']['exposureEv'] == exposure
            assert not manifest['gradeSettings']['toneMappingEnabled']
        rows = measure(images, route, route_output)
        compare(images, route_output)
        report['routes'][route] = dict(frames=rows, captures=fingerprints)
    write_json(output / 'report.json', report)
    print(f'{2 * len(CASES) * FRAMES} Player frames; {2 * FRAMES} face motion samples', flush=True)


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
            captureScriptSha256=digest(Path(__file__))))
    for route in ('fixed', 'orbit'):
        for case in CASES:
            project = create_scene(output / route / case, route, case)
            if args.executable:
                capture(player, project, case)
    if args.executable:
        assert digest(player) == pinned
        analyze(output)


if __name__ == '__main__':
    main()
