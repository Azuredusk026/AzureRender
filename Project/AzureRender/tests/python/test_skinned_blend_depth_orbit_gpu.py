"""Capture or analyze the original skinned fabric fixture on a scripted orbit."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from create_visibility_fixture import component
import test_skinned_blend_depth_gpu as fixture


FPS, FRAMES = 60, 86
# Fixed simulation step, orbital azimuth, yaw away from the character.
KEYS = ((0, 0, 0), (5, 0, 0), (28, 180, 0), (34, 180, 0),
        (40, 180, 86), (45, 180, 86), (52, 180, 0), (58, 180, 0),
        (80, 360, 0), (85, 360, 0))
POSES = [(float(np.interp(i, [key[0] for key in KEYS], [key[1] for key in KEYS])),
          float(np.interp(i, [key[0] for key in KEYS], [key[2] for key in KEYS])))
         for i in range(FRAMES)]
STATES = ('default', 'off', 'on')
CONTROLS = ('core-only', 'plain', 'opaque', 'near-only', 'far-only')
CASES = (*CONTROLS, *STATES, *(name + '-fixed' for name in STATES))
SHELL_COLOR = (.75, .60, .05)


def create_scene(folder, case):
    baseline_case = 'off' if case.startswith('default') else case
    project = fixture.create_scene(folder, baseline_case)
    assets = folder / 'assets'
    if case.startswith('default'):
        model = json.loads((assets / 'fabric.gltf').read_bytes())
        del model['materials'][1]['extras']['azureRenderMaterial']['blendDepth']
        fixture.write_json(assets / 'fabric.gltf', model)
    level_path = assets / 'scene.azurelevel'
    level = json.loads(level_path.read_bytes())
    if case == 'core-only':
        level['resources'] = [node for node in level['resources'] if node['id'] != 'stage']
        level['nodes'] = [node for node in level['nodes'] if node['id'] != 'stage']
        (assets / 'stage.gltf').unlink()
    else:
        stage_path = assets / 'stage.gltf'
        stage = json.loads(stage_path.read_bytes())
        # Both sides of the rig remain open to the camera.
        stage['nodes'] = stage['nodes'][1:]
        stage['scenes'][0]['nodes'] = [0]
        fixture.write_json(stage_path, stage)
    camera = next(node for node in level['nodes'] if node['id'] == 'camera')
    camera['components']['azure.script'] = component('azure.script', dict(asset='assets:/orbit.lua', enabled=True))
    fixture.write_json(level_path, level)
    poses = ',\n'.join(f'    {{{azimuth:.9f}, {offset:.9f}}}' for azimuth, offset in POSES)
    (assets / 'orbit.lua').write_text(
        f'local poses = {{\n{poses}\n}}\n'
        'local step = 1\n'
        'function update(dt)\n'
        '    step = math.min(step + 1, #poses)\n'
        '    local azimuth = math.rad(poses[step][1])\n'
        f"    self:set('azure.transform', 'translation', {{{fixture.CAMERA} * math.sin(azimuth), 0, {fixture.CAMERA} * math.cos(azimuth)}})\n"
        "    self:set('azure.transform', 'rotation', {0, poses[step][1] + poses[step][2], 0})\n"
        'end\n', encoding='utf-8')
    return project


def camera(frame):
    # The scene camera uses the previous fixed simulation pose for rendering.
    azimuth, offset = POSES[max(frame - 1, 0)]
    orbit = np.radians(azimuth)
    yaw = np.radians(azimuth + offset)
    origin = fixture.CAMERA * np.array([np.sin(orbit), 0, np.cos(orbit)])
    forward = np.array([-np.sin(yaw), 0, -np.cos(yaw)])
    right = np.array([np.cos(yaw), 0, -np.sin(yaw)])
    axis = ((np.arange(fixture.SIZE) + .5) / fixture.SIZE * 2 - 1) * np.tan(np.radians(fixture.FOV) / 2)
    rays = forward + axis[np.newaxis, :, np.newaxis] * right
    rays = rays - axis[:, np.newaxis, np.newaxis] * np.array([0, 1, 0])
    return azimuth, offset, origin, rays


def plane_depth(rect, origin, rays, displacement=0):
    left, right, low, high, z, weight = rect
    t = np.divide(z - origin[2], rays[..., 2],
                  out=np.full(rays.shape[:2], -1.), where=np.abs(rays[..., 2]) > 1e-9)
    x = origin[0] + t * rays[..., 0] - displacement * weight
    y = origin[1] + t * rays[..., 1]
    return np.where((t > .1) & (t < 20) & (left <= x) & (x <= right) & (low <= y) & (y <= high), t, np.inf)


def mask_band(mask, width):
    shape = Image.fromarray(mask.astype(np.uint8))
    outer = np.asarray(shape.filter(ImageFilter.MaxFilter(width))) > 0
    inner = np.asarray(shape.filter(ImageFilter.MinFilter(width))) > 0
    return outer ^ inner


def blend(base, visible, color):
    base[visible] = (base[visible] + color) * .5


def measure(images, output):
    rows = []
    for index in range(FRAMES):
        core, plain, opaque, only_a, only_b, default, off, on = (images[case][index] for case in (*CONTROLS, *STATES))
        azimuth, offset, origin, rays = camera(index)
        displacement = np.interp(index / FPS, fixture.TIMES, fixture.TRANSLATIONS)
        a_depth, b_depth, blocker_depth = (plane_depth(rect, origin, rays, displacement)
            for rect in (fixture.NEAR, fixture.FAR, fixture.OCCLUDER))
        full_body = fixture.match(core, fixture.BODY)
        body = fixture.match(plain, fixture.BODY)
        blocker = fixture.match(plain, fixture.BLOCKER)
        shell = np.any(opaque != plain, axis=2)
        assert (fixture.match(opaque, SHELL_COLOR) == shell).all(), (index, 'outline palette')
        front_rays = rays[..., 2] < 0
        # The core lies wholly between both fabric planes. For an intersecting
        # ray the sign of Z therefore orders it relative to either plane.
        expected_blocker = np.isfinite(blocker_depth) & (~full_body | front_rays)
        stable = ~mask_band(np.isfinite(blocker_depth), 3)
        assert np.array_equal(blocker[stable], expected_blocker[stable]), (index, 'blocker projection')
        assert np.array_equal(plain[~blocker], core[~blocker]), (index, 'opaque core reentry')
        assert not (shell & blocker & front_rays).any(), (index, 'outline leaked through front blocker')
        shape = Image.fromarray(full_body.astype(np.uint8))
        assert not (shell & (np.asarray(shape.filter(ImageFilter.MaxFilter(19))) == 0)).any(), (index, 'loose outline')
        assert not (shell & (np.asarray(shape.filter(ImageFilter.MinFilter(5))) > 0)).any(), (index, 'outline inside core')

        a_projected, b_projected = np.isfinite(a_depth), np.isfinite(b_depth)
        stable &= ~(mask_band(a_projected, 5) | mask_band(b_projected, 5))
        expected_a = a_projected & (~body | front_rays) & (~blocker | (a_depth < blocker_depth))
        expected_b = b_projected & (~body | ~front_rays) & (~blocker | (b_depth < blocker_depth))
        a = fixture.visible_layer(only_a, opaque, fixture.NEAR_LIGHT, expected_a, stable, index, 'panel A')
        b = fixture.visible_layer(only_b, opaque, fixture.FAR_LIGHT, expected_b, stable, index, 'panel B')
        # For pixels on the projected boundary a plane hit can round to the
        # other side of a triangle edge. Its depth order still follows ray Z.
        overlap = a & b
        rejected = overlap & front_rays
        assert np.array_equal((a_depth < b_depth)[overlap & stable], rejected[overlap & stable]), index
        base = fixture.linear(opaque)
        blend(base, a, fixture.NEAR_LIGHT)
        expected_on = base.copy()
        blend(base, b, fixture.FAR_LIGHT)
        blend(expected_on, b & ~rejected, fixture.FAR_LIGHT)
        maximum_error = max(float(np.abs(fixture.linear(actual) - expected).max())
                            for actual, expected in ((off, base), (on, expected_on)))
        assert maximum_error <= .008, (index, 'A then B composition', maximum_error)
        assert np.array_equal(np.max(np.abs(off - on), axis=2) > 2, rejected), (index, 'strict depth writing')
        assert np.array_equal(default, off), (index, 'missing profile differs from explicit off')
        assert np.array_equal(images['default-fixed'][index], images['off-fixed'][index]), (index, 'fixed default')
        fixed_error = max(int(np.abs(images[case][index] - images[case + '-fixed'][index]).max()) for case in STATES)
        assert fixed_error <= 2, (index, 'descriptor and skinning parity', fixed_error)
        owners = np.full((*body.shape, 3), (72, 72, 72), dtype=np.uint8)
        owners[body] = fixture.OWNER_COLORS['core']
        owners[blocker] = fixture.OWNER_COLORS['blocker']
        Image.fromarray(owners).save(output / f'owner_off_{index:06}.png')
        owners[a] = fixture.OWNER_COLORS['near']
        Image.fromarray(owners).save(output / f'owner_on_{index:06}.png')
        rows.append(dict(frame=index, azimuth=azimuth, yawOffset=offset, camera=origin.tolist(),
            skinnedJointX=float(displacement), core=int(body.sum()), outline=int(shell.sum()),
            blocker=int(blocker.sum()), blockerBehindOutline=int((blocker & shell).sum()),
            panelAVisible=int(a.sum()), panelBVisibleWithoutWrite=int(b.sum()),
            panelBRejectedByWrite=int(rejected.sum()), panelBNearerAndVisible=int((overlap & ~front_rays).sum()),
            outlineAffectedByWrite=int((shell & rejected).sum()), boundarySamples=int((~stable).sum()),
            maxLinearError=maximum_error, maxFixedByteError=fixed_error))
    assert min(rows[i]['panelBRejectedByWrite'] for i in range(5)) > 100
    assert max(row['panelBNearerAndVisible'] for row in rows[29:35]) > 100
    assert max(row['outlineAffectedByWrite'] for row in rows) > 50
    for index in (42, 43, 44, 45):
        row = rows[index]
        assert not any(row[key] for key in ('core', 'outline', 'blocker', 'panelAVisible', 'panelBVisibleWithoutWrite')), row
    assert rows[55]['outline'] > 30 and rows[55]['panelBNearerAndVisible'] > 100, rows[55]
    assert np.array_equal(images['on'][0], images['on'][-1]), 'Return to front at the held initial pose'
    return rows


def comparison(images, output):
    labels = ('Outline', 'Depth write off', 'Depth write on', 'Owner off', 'Owner on')
    frames = (0, 16, 30, 43, 55, 70, FRAMES - 1)
    size = fixture.SIZE
    sheet = Image.new('RGB', (len(labels) * size, len(frames) * (size + 20)), (28, 31, 36))
    draw = ImageDraw.Draw(sheet)
    for row, index in enumerate(frames):
        crops = [Image.fromarray(images[name][index].astype(np.uint8)) for name in ('opaque', 'off', 'on')]
        for state in ('off', 'on'):
            with Image.open(output / f'owner_{state}_{index:06}.png') as owners:
                crops.append(owners.copy())
        for column, (label, crop) in enumerate(zip(labels, crops)):
            x, y = column * size, row * (size + 20)
            draw.text((x + 5, y + 4), f'{index:02} {label}', fill='white')
            sheet.paste(crop, (x, y + 20))
    sheet.save(output / 'comparison.png')


def analyze(output):
    source = json.loads((output / 'input.json').read_bytes())
    images, fingerprints = {}, {}
    for case in CASES:
        folder = output / case
        images[case], fingerprints[case] = fixture.load_case(folder, source['player'], frames=FRAMES)
        runtime = json.loads((folder / 'runtime.json').read_bytes())
        assert runtime['activeScripts'] == 1 and runtime['fixedSteps'] == FRAMES - 1, case
    for suffix in ('', '-fixed'):
        assets = {case: output / (case + suffix) / 'assets' for case in STATES}
        for name in ('orbit.lua', 'scene.azurelevel', 'stage.gltf'):
            assert len({(folder / name).read_bytes() for folder in assets.values()}) == 1, (suffix, name)
        off = json.loads((assets['off'] / 'fabric.gltf').read_bytes())
        profile = off['materials'][1]['extras']['azureRenderMaterial']
        assert profile.pop('blendDepth') == dict(schemaVersion=1, write=False, compare='less')
        assert off == json.loads((assets['default'] / 'fabric.gltf').read_bytes()), suffix
        profile['blendDepth'] = dict(schemaVersion=1, write=True, compare='less')
        assert off == json.loads((assets['on'] / 'fabric.gltf').read_bytes()), suffix
    rows = measure(images, output)
    comparison(images, output)
    fixture.write_json(output / 'report.json', dict(status='passed', fps=FPS, size=fixture.SIZE,
        **source, frames=rows, captures=fingerprints))
    print(f'{len(CASES) * FRAMES} Player frames; {FRAMES} paired occlusion samples', flush=True)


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
        player_sha = fixture.digest(player)
        fixture.write_json(output / 'input.json', dict(player=str(player), playerSha256=player_sha,
            orbitSha256=fixture.digest(Path(__file__)), fixtureSha256=fixture.digest(Path(fixture.__file__))))
    for case in CASES:
        project = create_scene(output / case, case)
        if args.executable:
            fixture.capture_case(player, project, fps=FPS, frames=FRAMES)
    if args.executable:
        assert fixture.digest(player) == player_sha
        analyze(output)


if __name__ == '__main__':
    main()
