"""Replay the original skinned fabric depth fixture through AzurePlayer.

Pass --executable to capture and measure a fixed-step route. Without a Player,
generate the standalone projects. Use --analyze with a completed capture to
recheck it without using the GPU.
"""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import base64
import copy
import hashlib
import json
from pathlib import Path
import re
import subprocess

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from create_visibility_fixture import component, surface
from test_outline_projection_gpu import sphere
from test_unlit_texture_layers_gpu import linear


SIZE, FPS, FRAMES = 192, 30, 33
CAMERA, FOV = 3, 55
TIMES = [0, 4 / FPS, 15 / FPS, 16 / FPS, 28 / FPS, 2]
TRANSLATIONS = [-.33, -.33, .42, .42, -.33, -.33]
PLATE, BLOCKER, BODY = [.08, .08, .08], [.05, .32, .44], [.18, .11, .28]
NEAR_LIGHT, FAR_LIGHT = [.4, 0, 0], [0, .4, 0]
# xmin, xmax, ymin, ymax, z, moving-joint weight
NEAR = (-.85, .58, -.65, .22, .36, .65)
FAR = (-.55, .88, -.48, .62, -.39, .30)
OCCLUDER = (-.13, .45, .10, .40, .63, 0)
PLATE_RECT = (-2, 2, -2, 2, -.65, 0)
COLOUR_CASES = ('core-only', 'plain', 'opaque', 'near-only', 'far-only', 'off', 'on')
CASES = (*COLOUR_CASES, 'off-fixed', 'on-fixed')
OWNER_COLORS = {'plate': (72, 72, 72), 'core': (110, 75, 182),
                'blocker': (32, 156, 207), 'near': (220, 67, 59)}


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def encode(values):
    values = np.asarray(values)
    return np.rint(np.where(values <= .0031308, values * 12.92,
                            1.055 * values ** (1 / 2.4) - .055) * 255)


def material(name, color, emission=None):
    profile = dict(schemaVersion=2, **{'class': 'generic'})
    data = dict(name=name, doubleSided=True, extras=dict(azureRenderMaterial=profile),
                pbrMetallicRoughness=dict(baseColorFactor=color, metallicFactor=0, roughnessFactor=1))
    if emission is None:
        profile.update(features=['unlit-surface'], surface=dict(schemaVersion=1, lighting='unlit'))
    else:
        data.update(alphaMode='BLEND', emissiveFactor=emission)
        profile.update(features=['emissive-mask'], **{'class': 'fabric'})
    return data


def create_stage(path, include_blocker):
    # The stage is a separate instance. The rig outline's instance mask covers
    # every opaque primitive in the rig, irrespective of its depth.
    surface(path, double_sided=True)
    stage = json.loads(path.read_bytes())
    stage['materials'] = [material('Rear plate', [*PLATE, 1]), material('Opaque blocker', [*BLOCKER, 1])]
    rear = stage['meshes'][0]
    front = copy.deepcopy(rear)
    front['primitives'][0]['material'] = 1
    stage['meshes'] = [rear, front]
    stage['nodes'] = []
    for slot, rect in enumerate((PLATE_RECT, OCCLUDER) if include_blocker else (PLATE_RECT,)):
        left, right, low, high, z, _ = rect
        stage['nodes'].append(dict(mesh=slot, translation=[(left + right) / 2, (low + high) / 2, z],
                                   scale=[right - left, high - low, 1]))
    stage['scenes'][0]['nodes'] = list(range(len(stage['nodes'])))
    write_json(path, stage)


def create_scene(folder, case):
    assets = folder / 'assets'
    assets.mkdir(parents=True, exist_ok=False)
    model, payload, positions = sphere()
    model['asset'].update(generator='AzureRender original skinned fabric depth fixture',
                          extras={'license': 'CC0-1.0'})

    def append(values, kind, integer=False, bounds=False):
        data = np.asarray(values, dtype='<u2' if integer else '<f4')
        payload.extend(bytes(-len(payload) % 4))
        view = len(model['bufferViews'])
        model['bufferViews'].append(dict(buffer=0, byteOffset=len(payload), byteLength=data.nbytes))
        payload.extend(data.tobytes())
        accessor = dict(bufferView=view, componentType=5123 if integer else 5126,
                        count=len(data), type=kind)
        if bounds:
            accessor.update(min=np.atleast_1d(data.min(axis=0)).tolist(),
                            max=np.atleast_1d(data.max(axis=0)).tolist())
        index = len(model['accessors'])
        model['accessors'].append(accessor)
        return index

    def skin(primitive, weights):
        count = len(weights)
        primitive['attributes'].update(
            JOINTS_0=append([(0, 1, 0, 0)] * count, 'VEC4', integer=True),
            WEIGHTS_0=append([(1 - weight, weight, 0, 0) for weight in weights], 'VEC4'))

    def panel(rect, slot):
        left, right, low, high, z, weight = rect
        positions = [(left, low, z), (right, low, z), (right, high, z), (left, high, z)]
        primitive = dict(material=slot, indices=append([0, 1, 2, 0, 2, 3], 'SCALAR', integer=True),
                         attributes=dict(POSITION=append(positions, 'VEC3', bounds=True),
                                         NORMAL=append([(0, 0, 1)] * 4, 'VEC3'),
                                         TEXCOORD_0=append([(0, 0), (1, 0), (1, 1), (0, 1)], 'VEC2')))
        skin(primitive, [weight] * 4)
        return primitive

    body = model['meshes'][0]['primitives'][0]
    position = model['accessors'][body['attributes']['POSITION']]
    size = np.array([.39, .46, .28])
    vertices = np.asarray(np.asarray(positions) * size, dtype='<f4')
    payload[:vertices.nbytes] = vertices.tobytes()
    position.update(min=vertices.min(axis=0).tolist(), max=vertices.max(axis=0).tolist())
    skin(body, [.55 + .39 * y for x, y, z in positions])

    model['nodes'] = [dict(name='FabricMesh', mesh=0, skin=0),
                      dict(name='RootJoint', children=[2]), dict(name='FabricJoint')]
    model['scenes'][0]['nodes'] = [0, 1]
    inverse = append([np.eye(4).flatten()] * 2, 'MAT4')
    model['skins'] = [dict(skeleton=1, joints=[1, 2], inverseBindMatrices=inverse)]
    times = append(TIMES, 'SCALAR', bounds=True)
    moves = append([(x, 0, 0) for x in TRANSLATIONS], 'VEC3')
    model['animations'] = [dict(name='sway', samplers=[dict(input=times, output=moves, interpolation='LINEAR')],
                                channels=[dict(sampler=0, target=dict(node=2, path='translation'))])]
    near = material('Near fabric', [0, 0, 0, .5], NEAR_LIGHT)
    near['extras']['azureRenderMaterial']['blendDepth'] = dict(
        schemaVersion=1, write=case.startswith('on'), compare='less')
    shell = material('Skinned core', [0, 0, 0, 1])
    shell.update(emissiveFactor=BODY, doubleSided=False)
    profile = shell['extras']['azureRenderMaterial']
    profile.pop('surface')
    profile['features'] = ['emissive-mask']
    if case not in ('core-only', 'plain'):
        profile['features'].append('silhouette-outline')
        profile['outlineSurface'] = dict(schemaVersion=1, mode='view-scaled',
            width=3, minimumPixels=1, depthPrepass=True, color=[.75, .6, .05])
    model['materials'] = [shell, near, material('Far fabric', [0, 0, 0, .5], FAR_LIGHT)]
    primitives = [body]
    # Submit near first so a subsequent far fragment can observe its depth.
    if case not in ('core-only', 'plain', 'opaque', 'far-only'):
        primitives.append(panel(NEAR, 1))
    if case not in ('core-only', 'plain', 'opaque', 'near-only'):
        primitives.append(panel(FAR, 2))
    model['meshes'][0]['primitives'] = primitives
    model['buffers'] = [dict(byteLength=len(payload),
        uri='data:application/octet-stream;base64,' + base64.b64encode(payload).decode())]
    write_json(assets / 'fabric.gltf', model)
    create_stage(assets / 'stage.gltf', include_blocker=case != 'core-only')
    project = folder / 'fixture.azureproject'
    write_json(project, dict(schemaVersion=1, id='skinned-depth', name='Skinned fabric depth',
        mounts=[dict(name='assets', path='assets')], startupScene='assets:/scene.azurelevel'))
    write_json(assets / 'scene.azurelevel', dict(schemaVersion=1, id='skinned-depth', sceneType='character',
        resources=[dict(id='rig', asset='assets:/fabric.gltf'), dict(id='stage', asset='assets:/stage.gltf')], lights=[],
        nodes=[dict(id='rig', resourceId='rig'), dict(id='stage', resourceId='stage'),
               dict(id='camera', components={
            'azure.transform': component('azure.transform', dict(translation=[0, 0, CAMERA])),
            'azure.camera': dict(type='azure.camera', version=2,
                data=dict(enabled=True, priority=1, fieldOfView=FOV, nearPlane=.1, farPlane=20))})],
        renderSettings=dict(schemaVersion=20, sceneLighting=True, skyIntensity=0, platform=False,
            background=False, stylized=False, silhouetteOutline=True, innerOutline=False,
            bloomEnabled=False, antiAliasing=0, exposure=0, toneMapping=False, contrast=1, saturation=1)))
    return project


def projected_panel(rect, displacement, margin=0):
    left, right, low, high, z, weight = rect
    half = (CAMERA - z) * np.tan(np.radians(FOV) / 2)
    axis = ((np.arange(SIZE) + .5) / SIZE * 2 - 1) * half
    pad = margin * 2 * half / SIZE
    x = axis[np.newaxis] - displacement * weight
    y = -axis[:, np.newaxis]
    return (x >= left - pad) & (x <= right + pad) & (y >= low - pad) & (y <= high + pad)


def match(image, color):
    return np.max(np.abs(image - encode(color)), axis=2) <= 1


def visible_layer(image, opaque, source, predicted, stable, frame, layer):
    visible = np.max(np.abs(image - opaque), axis=2) > 2
    assert np.array_equal(visible[stable], predicted[stable]), (frame, layer, 'single-layer coverage')
    base = linear(opaque)
    base[visible] = (base[visible] + source) * .5
    assert np.max(np.abs(linear(image) - base)) <= .008, (frame, layer, 'single-layer alpha')
    return visible


def measure(images, output):
    rows = []
    for i, (core, plain, opaque, near_only, far_only, off, on) in enumerate(
            zip(*(images[case] for case in COLOUR_CASES))):
        shift = np.interp(i / FPS, TIMES, TRANSLATIONS)
        near, far = (projected_panel(rect, shift) for rect in (NEAR, FAR))
        stable = np.ones_like(near)
        for rect in (NEAR, FAR, OCCLUDER):
            stable &= ~(projected_panel(rect, shift, 1) ^ projected_panel(rect, shift, -1))
        blocker = match(plain, BLOCKER)
        assert np.array_equal(blocker[stable], projected_panel(OCCLUDER, shift)[stable]), i
        body = match(plain, BODY)
        assert (body | blocker | match(plain, PLATE)).all(), i
        full_body = match(core, BODY)
        assert (full_body | match(core, PLATE)).all() and np.array_equal(plain[~blocker], core[~blocker]), i
        shell = np.any(opaque != plain, axis=2)
        assert shell.any() and not (shell & blocker).any(), i
        shape = Image.fromarray(full_body.astype(np.uint8))
        expanded_body = np.asarray(shape.filter(ImageFilter.MaxFilter(19))) > 0
        inner_body = np.asarray(shape.filter(ImageFilter.MinFilter(5))) > 0
        assert not (shell & ~expanded_body).any(), (i, 'detached skinned shell')
        assert not (shell & inner_body).any(), (i, 'shell outside its contour band')
        # Use isolated draws to resolve pixel-center ties on the moving panel rims.
        near_visible = visible_layer(near_only, opaque, NEAR_LIGHT, near & ~blocker, stable, i, 'near')
        far_visible = visible_layer(far_only, opaque, FAR_LIGHT, far & ~(body | blocker), stable, i, 'far')
        assert not ((near_visible | far_visible) & blocker).any(), (i, 'opaque blocker coverage')
        both = near_visible & far_visible
        base = linear(opaque)
        expected_off = base.copy()
        expected_off[near_visible] = (base[near_visible] + NEAR_LIGHT) * .5
        expected_on = expected_off.copy()
        expected_off[far_visible] = (expected_off[far_visible] + FAR_LIGHT) * .5
        far_survives = far_visible & ~near_visible
        expected_on[far_survives] = (expected_on[far_survives] + FAR_LIGHT) * .5

        errors = [np.max(np.abs(linear(colour) - expected), axis=2)
                  for colour, expected in ((off, expected_off), (on, expected_on))]
        maximum = float(max(error.max() for error in errors))
        assert maximum <= .008, (i, 'depth/composite mismatch', maximum,
            [np.unravel_index(np.argmax(error), error.shape) for error in errors])
        delta = np.max(np.abs(off - on), axis=2)
        assert np.array_equal(delta > 2, both), (i, 'changed depth ownership')
        assert (delta[blocker] <= 1).all(), (i, 'opaque foreground leak')
        fixed_error = max(int(np.max(np.abs(images[case][i] - images[case + '-fixed'][i])))
                          for case in ('off', 'on'))
        assert fixed_error <= 2, (i, 'fixed descriptors and vertex skinning', fixed_error)

        # The color-only outline and the far layer can contribute without owning depth.
        owners = np.full((*body.shape, 3), OWNER_COLORS['plate'], dtype=np.uint8)
        owners[body] = OWNER_COLORS['core']
        owners[blocker] = OWNER_COLORS['blocker']
        Image.fromarray(owners).save(output / f'owners_off_{i:06}.png')
        owners[near_visible] = OWNER_COLORS['near']
        rows.append(dict(frame=i, movingJointX=float(shift), shellPixels=int(shell.sum()),
            shellCentroidX=float(np.nonzero(shell)[1].mean()), shellFarOnlyPixels=int((shell & far_survives).sum()),
            shellOverlapPixels=int((shell & both).sum()), opaqueBlockerPixels=int(blocker.sum()),
            opaqueCorePixels=int(body.sum()), nearDepthOwnerPixels=int(near_visible.sum()),
            farRejectedByNearPixels=int(both.sum()), farVisibleWithDepthWritePixels=int(far_survives.sum()),
            isolatedBoundaryPixels=int((~stable).sum()), changedBoundaryPixels=int((both & ~stable).sum()),
            maxLinearError=maximum, maxFixedModeByteError=fixed_error))
        Image.fromarray(owners).save(output / f'owners_on_{i:06}.png')
    assert min(row['farRejectedByNearPixels'] for row in rows) > 100
    assert sum(row['shellOverlapPixels'] for row in rows) > 100
    assert sum(row['shellFarOnlyPixels'] for row in rows) > 100
    edge_x = [row['shellCentroidX'] for row in rows]
    assert max(edge_x) - min(edge_x) > 10, 'The skinned contour must cross the overlap in motion'
    assert np.array_equal(images['on'][0], images['on'][4])
    assert np.array_equal(images['on'][0], images['on'][-1])
    return rows


def contact_sheet(images, output):
    labels = ('Outline control', 'Depth write off', 'Depth write on', 'Owner off', 'Owner on')
    indices = (0, 10, 15, 23, FRAMES - 1)
    row_height = SIZE + 20
    sheet = Image.new('RGB', (len(labels) * SIZE, len(indices) * row_height), (28, 31, 36))
    draw = ImageDraw.Draw(sheet)
    for row, frame in enumerate(indices):
        maps = [Image.fromarray(images[case][frame].astype(np.uint8)) for case in ('opaque', 'off', 'on')]
        for state in ('off', 'on'):
            with Image.open(output / f'owners_{state}_{frame:06}.png') as owners:
                maps.append(owners.copy())
        for column, (label, image) in enumerate(zip(labels, maps)):
            x, y = column * SIZE, row * row_height
            draw.text((x + 5, y + 4), f'{frame:02}  {label}', fill=(240, 240, 240))
            sheet.paste(image, (x, y + 20))
    sheet.save(output / 'comparison.png')


def capture_case(player, project, *, fps=FPS, frames=FRAMES):
    folder = project.parent
    command = [str(player), '--project', str(project), '--width', str(SIZE), '--height', str(SIZE),
        '--capture-dir', str(folder / 'frames'), '--capture-frames', str(frames), '--capture-fps', str(fps),
        '--fixed-frame-step', '--qa-camera', 'scene', '--qa-light', 'scene', '--qa-animation',
        '--runtime-report', str(folder / 'runtime.json')]
    if folder.name.endswith('-fixed'):
        command.extend(('--disable-bindless', '--disable-compute-skinning', '--disable-parallel-recording'))
    write_json(folder / 'command.json', command)
    print(folder.name, flush=True)
    with (folder / 'player.log').open('wb') as log:
        subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)


def load_case(folder, player, *, frames=FRAMES):
    command = json.loads((folder / 'command.json').read_bytes())
    assert command[0] == player, folder
    log = (folder / 'player.log').read_text(encoding='utf-8', errors='replace')
    assert 'Allocator after unload: buffers=0 images=0' in log, folder
    assert not re.search(r'VUID-|Validation (?:Error|Warning)|SYNC-HAZARD|\[error\]', log), folder
    runtime = json.loads((folder / 'runtime.json').read_bytes())
    assert not runtime['presentationErrors'] and not runtime['scriptErrors'], folder
    manifest = json.loads((folder / 'frames/capture_manifest.json').read_bytes())
    assert manifest['qaAnimation'] and manifest['antiAliasing'] == 0, folder
    paths = sorted((folder / 'frames').glob('frame_*.png'))
    assert len(paths) == frames, folder
    return [np.asarray(Image.open(path).convert('RGB'), dtype=np.int16) for path in paths], {
        path.name: digest(path) for path in paths}


def run(player, output):
    output.mkdir(parents=True, exist_ok=False)
    player_sha = digest(player)
    write_json(output / 'input.json', dict(player=str(player), playerSha256=player_sha,
                                          fixtureSha256=digest(Path(__file__))))
    for case in CASES:
        capture_case(player, create_scene(output / case, case))
    assert digest(player) == player_sha
    analyze(output)


def analyze(output):
    images, captures = {}, {}
    source = json.loads((output / 'input.json').read_bytes())
    for case in CASES:
        images[case], captures[case] = load_case(output / case, source['player'])
    for suffix in ('', '-fixed'):
        off, on = (output / (case + suffix) / 'assets' for case in ('off', 'on'))
        assert (off / 'scene.azurelevel').read_bytes() == (on / 'scene.azurelevel').read_bytes()
        lineage = json.loads((off / 'fabric.gltf').read_bytes())
        depth = lineage['materials'][1]['extras']['azureRenderMaterial']['blendDepth']
        assert depth['write'] is False
        depth['write'] = True
        assert lineage == json.loads((on / 'fabric.gltf').read_bytes())
        assert (off / 'stage.gltf').read_bytes() == (on / 'stage.gltf').read_bytes()
    rows = measure(images, output)
    contact_sheet(images, output)
    write_json(output / 'report.json', dict(status='passed', fps=FPS, size=SIZE,
        playerSha256=source['playerSha256'], fixtureSha256=source['fixtureSha256'], depthOwnerColors=OWNER_COLORS,
        frames=rows, captures=captures))
    print(f'{len(CASES) * FRAMES} frames, {len(rows) * 2} depth ownership maps', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--executable', type=Path)
    mode.add_argument('--analyze', action='store_true')
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if args.executable:
        run(args.executable.resolve(), args.output.resolve())
    elif args.analyze:
        analyze(args.output.resolve())
    else:
        for name in CASES:
            create_scene(args.output.resolve() / name, name)
