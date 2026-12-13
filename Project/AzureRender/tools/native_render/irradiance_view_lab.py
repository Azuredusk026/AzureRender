"""Check material AO and incident lighting against known public scene inputs."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess

from PIL import Image

from native_render.irradiance_lab import field, truth
from native_render.light_lab import generate


def fixture(project, scenario):
    generate(project, 'dark' if scenario == 'grid' else 'point')
    sky = (.12, .08, .04)
    (project / 'global.azenv').write_bytes(
        b'AZENV001' + struct.pack('<III', 2, 1, 1) + struct.pack('<8e', *(*sky, 1) * 2))
    path = project / 'level.azurelevel'
    level = json.loads(path.read_bytes())
    level['renderSettings']['skyIntensity'] = 1
    cells = None
    if scenario == 'grid':
        cells = field(project / 'field.aziv', missing=True)
        level['irradianceVolume'] = dict(version=1, asset='assets:/field.aziv', enabled=True, intensity=1)
    else:
        # The beauty image must retain fog, but it must never tint a diagnostic.
        projection = dict(schemaVersion=1, extent=[128, 128], pixelOrigin='upper-left',
                          framePhase=0, pixelCenterOffset=.5, jitterRadius=0,
                          depthEncoding=[0, 1, 1], minimumViewDepth=0, nearFadeWidth=1e-6)
        layer = dict(density=.15, heightFalloff=0, referenceHeight=0, scatteringColor=[.2, .4, .6])
        height = dict(schemaVersion=1, layers=[layer], startViewDepth=0,
                      minimumTransmittance=0, transmittanceBias=[0, 0, 0, 0])
        level['viewFog'] = dict(schemaVersion=2, enabled=True, asset='', captureView=None,
                                projection=projection, analytic=dict(schemaVersion=1, aerial=None, height=height))
    path.write_text(json.dumps(level), encoding='utf-8')

    # A colored, partially occluded surface distinguishes irradiance from ambient diffuse.
    path = project / 'plane.gltf'
    mesh = json.loads(path.read_bytes())
    Image.new('RGBA', (4, 4), (64, 192, 0, 255)).save(project / 'orm.png')
    mesh['images'] = [{'uri': 'orm.png'}]
    mesh['textures'] = [{'source': 0}]
    material = mesh['materials'][0]
    material['pbrMetallicRoughness'].update(
        baseColorFactor=[.25, .36, .49, 1], metallicRoughnessTexture={'index': 0})
    if scenario == 'grid':
        material['extras'] = {'azureRenderMaterial': {
            'schemaVersion': 1, 'class': 'generic', 'features': ['surface-ao']}}
    path.write_text(json.dumps(mesh), encoding='utf-8')
    return cells, sky


def capture(player, project, output, view, ev=None):
    output.mkdir()
    args = [str(player), '--project', str(project / 'lab.azureproject'),
            '--environment', str(project / 'global.azenv'), '--save-root', str(project.parent / 'save'),
            '--headless', '--width', '128', '--height', '128', '--fixed-frame-step',
            '--capture-frames', '1', '--capture-dir', str(output / 'frames'),
            '--runtime-report', str(output / 'runtime.json')]
    if view:
        args.extend(['--qa-camera', 'scene', '--qa-light', 'scene', '--qa-isolation', view])
    if ev is not None:
        args.extend(['--qa-exposure', str(ev)])
    log = output / 'player.log'
    with log.open('wb') as stream:
        subprocess.run(args, stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=120, cwd=output)
    text = log.read_text(errors='replace')
    runtime = json.loads((output / 'runtime.json').read_bytes())
    if ('Allocator after unload: buffers=0 images=0' not in text or 'VUID-' in text
            or 'Validation Error' in text or runtime['presentationErrors'] or runtime['scriptErrors']):
        raise RuntimeError(f'Invalid execution receipt in {output}')
    manifest = json.loads((output / 'frames/capture_manifest.json').read_bytes())
    if view and (manifest['qaIsolation'] != view or manifest['qaExposureEv'] != (ev or 0)):
        raise RuntimeError(f'Unexpected component or exposure in {output}')
    fog_expected = view not in ('ao', 'indirect-irradiance') and 'viewFog' in json.loads((project / 'level.azurelevel').read_bytes())
    if manifest['viewFogEnabled'] != fog_expected:
        raise RuntimeError(f'Unexpected fog binding in {output}')
    if view == 'pre-grade':
        grade = manifest['gradeSettings']
        if grade['toneMappingEnabled'] or grade['lut']['asset'] or grade['exposureEv'] != ev:
            raise RuntimeError(f'Unexpected diagnostic transfer in {output}')
    with Image.open(output / 'frames/frame_000000.png') as image:
        return image.convert('RGB')


def linear(code):
    v = code / 255
    return v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4


def check_pre_grade(player, project, output):
    """Check the linear transfer independently of the authored display grade."""
    bright = capture(player, project, output / 'linear', 'pre-grade', 0)
    dark = capture(player, project, output / 'quarter', 'pre-grade', -2)
    samples = []
    for xy in [(64, 64), (40, 40), (88, 88)]:
        a, b = bright.getpixel(xy), dark.getpixel(xy)
        if max(a) >= 255 or max(a) < 16:
            raise AssertionError(('Unusable exposure pair', xy, a, b))
        error = max(abs(linear(x) * .25 - linear(y)) for x, y in zip(a, b))
        if error > .005:
            raise AssertionError(('Nonlinear exposure', xy, a, b, error))
        samples.append(dict(pixel=xy, base=a, quarter=b, maxError=error))
    return samples


def run(player, output, scenario, baseline=None, pre_grade=False):
    output.mkdir(parents=True, exist_ok=False)
    project = output / 'project'
    cells, sky = fixture(project, scenario)
    metrics = {}
    for view, ev in [('ao', None), ('indirect-irradiance', None), ('indirect-irradiance', -2)]:
        key = view if ev is None else view + '-minus2'
        image = capture(player, project, output / key, view, ev)
        measurements = []
        for x, y in [(64, 64), (40, 40), (88, 88)]:
            position = ((x + .5) / 16 - 4, 4 - (y + .5) / 16, 0)
            if view == 'ao':
                expected = [64 / 255 if cells else 1] * 3
            else:
                irradiance = truth(cells, position) if cells else sky
                expected = [v * 2 ** (ev or 0) for v in irradiance]
            pixel = image.getpixel((x, y))
            error = max(abs(linear(a) - b) for a, b in zip(pixel, expected))
            measurements.append(dict(x=x, y=y, pixel=pixel, expected=expected, error=error))
            if error >= .012:
                raise AssertionError((scenario, key, measurements[-1]))
        metrics[key] = measurements
    images = {'default': capture(player, project, output / 'default', None),
              'beauty': capture(player, project, output / 'beauty', 'beauty')}
    if baseline:
        images['baseline'] = capture(baseline, project, output / 'baseline', None)
    hashes = {key: hashlib.sha256(image.tobytes()).hexdigest() for key, image in images.items()}
    if len(set(hashes.values())) != 1:
        raise AssertionError(('Default image changed', hashes))
    metrics['rgbSha256'] = hashes
    if pre_grade:
        metrics['preGrade'] = check_pre_grade(player, project, output)
    (output / 'metrics.json').write_text(json.dumps(metrics, indent=2) + '\n', encoding='utf-8')
    return metrics


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--player', type=Path, required=True)
    parser.add_argument('--baseline', type=Path)
    parser.add_argument('--pre-grade', action='store_true', help='Check the pre-grade exposure pair')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--scenario', choices=('grid', 'sky'), required=True)
    options = parser.parse_args()
    run(options.player.resolve(), options.output.resolve(), options.scenario,
        options.baseline.resolve() if options.baseline else None, options.pre_grade)
