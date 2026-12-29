"""Exercise raster scene-color refraction through public project and glTF APIs."""
import engine_paths
import argparse
import base64
import copy
import io
import json
from pathlib import Path
import re
import subprocess
import tempfile
import numpy as np
from PIL import Image
from create_visibility_fixture import surface


def run(executable, root, quality="existing", expected_validation="enabled", *, retention=False):
    assets = root / 'assets'
    assets.mkdir(parents=True, exist_ok=False)
    surface(assets / 'rear.gltf', double_sided=True)
    source = json.loads((assets / 'rear.gltf').read_text())
    source['materials'][0].update(emissiveFactor=[.6, .15, .05])
    source['materials'][0]['pbrMetallicRoughness']['baseColorFactor'] = [0, 0, 0, 1]
    coplanar=copy.deepcopy(source['materials'][0]);coplanar['emissiveFactor']=[.05,.6,.15]
    source['materials'].append(coplanar)
    for mesh in source['meshes']:
        for primitive in list(mesh['primitives']):
            duplicate=copy.deepcopy(primitive);duplicate['material']=1;mesh['primitives'].append(duplicate)
    (assets / 'rear.gltf').write_text(json.dumps(source))
    surface(assets / 'glass.gltf', double_sided=True, alpha=True)
    glass = json.loads((assets / 'glass.gltf').read_text())
    image = io.BytesIO()
    Image.new('RGBA', (1, 1), (255, 128, 255, 255)).save(image, format='PNG')
    glass['images'] = [{'uri': 'data:image/png;base64,' + base64.b64encode(image.getvalue()).decode()}]
    glass['textures'] = [{'source': 0}]
    material = glass['materials'][0]
    material['pbrMetallicRoughness'].update(baseColorFactor=[0, 0, 0, .75], metallicFactor=0, roughnessFactor=1)
    material['extras'] = {'azureRenderMaterial': {'schemaVersion': 2, 'class': 'generic', 'features': ['scene-refraction'],
        'sceneRefraction': {'texture': 0, 'contribution': .8, 'brightness': 1, 'distortionStrength': 0}}}
    (assets / 'glass.gltf').write_text(json.dumps(glass))
    def component(kind, data):
        return {'type': kind, 'version': 1, 'data': data}
    level = {'schemaVersion': 1, 'id': 'refraction', 'sceneType': 'character', 'lights': [],
        'renderSettings': {'sceneLighting': True, 'skyIntensity': 0, 'skyMode': 2, 'skyColor': [0, 0, 0],
            'platform': False, 'silhouetteOutline': False, 'innerOutline': False, 'stylized': False,
            'bloomEnabled': False, 'antiAliasing': 0, 'exposure': 0, 'contrast': 1},
        'resources': [{'id': 'rear', 'asset': 'assets:/rear.gltf'}, {'id': 'glass', 'asset': 'assets:/glass.gltf'}],
        'nodes': [{'id': 'rear', 'resourceId': 'rear', 'components': {'azure.transform': component('azure.transform', {'translation': [0, 0, -1], 'scale': [4, 4, 4]})}},
            {'id': 'glass', 'resourceId': 'glass', 'components': {'azure.transform': component('azure.transform', {'translation': [0, 0, 0], 'scale': [2, 2, 2]})}},
            {'id': 'camera', 'components': {'azure.transform': component('azure.transform', {'translation': [0, 0, 3]}),
                'azure.camera': component('azure.camera', {'enabled': True, 'priority': 1, 'fieldOfView': 55})}}]}
    project = root / 'project.azureproject'
    project.write_text(json.dumps({'schemaVersion': 1, 'id': 'refraction', 'name': 'Refraction contract',
        'mounts': [{'name': 'assets', 'path': 'assets'}], 'startupScene': 'assets:/scene.azurelevel'}))
    results = {}
    # The left edge of the blue plane projects exactly onto the image center.
    # Shift by less than half a pixel: the nearest depth is still the rear
    # plane, but the adjacent bilinear color tap touches the blue plane.
    surface(assets / 'edge.gltf', double_sided=True)
    edge = json.loads((assets / 'edge.gltf').read_text())
    edge['materials'][0].update(emissiveFactor=[0, 0, 1])
    edge['materials'][0]['pbrMetallicRoughness']['baseColorFactor'] = [0, 0, 0, 1]
    (assets / 'edge.gltf').write_text(json.dumps(edge))
    modes = ['hidden', 'transmit', 'dark', 'fixed', 'foreground', 'background']
    if retention:
        modes = ['zero', 'part', 'all', 'fixed']
        # Eliminate the diffuse lobe and transmitted radiance. The only
        # variable on this surface is its retained indirect reflection.
        material['pbrMetallicRoughness'].update(baseColorFactor=[1, 1, 1, .75], metallicFactor=1, roughnessFactor=.25)
        level['renderSettings'].update(skyIntensity=2, skyColor=[1, .8, .6])
    for mode in modes:
        if mode == 'foreground':
            level['resources'].append({'id': 'edge', 'asset': 'assets:/edge.gltf'})
            level['nodes'].append({'id': 'edge', 'resourceId': 'edge', 'components': {
                'azure.transform': component('azure.transform',
                    {'translation': [.25, 0, 1], 'scale': [.5, 1, 1]})}})
            material['extras']['azureRenderMaterial']['sceneRefraction']['distortionStrength'] = .375 / 320
        if mode == 'background':
            level['nodes'][-1]['components']['azure.transform']['data']['translation'][2] = -.5
        level['nodes'][1]['components']['azure.renderable'] = component('azure.renderable', {'visible': mode != 'hidden'})
        material['extras']['azureRenderMaterial']['sceneRefraction']['brightness'] = 0 if mode == 'dark' else 1
        if retention:
            optical = material['extras']['azureRenderMaterial']['sceneRefraction']
            optical.update(brightness=0, environmentRetention={'zero': 0, 'part': .25}.get(mode, 1))
        (assets / 'glass.gltf').write_text(json.dumps(glass))
        (assets / 'scene.azurelevel').write_text(json.dumps(level))
        output = root / mode
        command = [str(executable.resolve()), '--project', str(project.resolve()), '--width', '320', '--height', '240',
            '--capture-dir', str(output.resolve()), '--capture-frames', '1', '--runtime-report', str((root / (mode + '-runtime.json')).resolve())]
        if quality=='multisample':command+=['--set','render.antiAliasing=4']
        if mode == 'fixed':
            command += ['--disable-bindless', '--disable-compute-skinning', '--disable-parallel-recording']
        result = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=120)
        (root / (mode + '.log')).write_text(result.stdout + result.stderr, encoding='utf-8')
        assert result.returncode == 0 and not re.search(r'VUID-|Validation Error|\[error\]', result.stdout + result.stderr), mode
        assert ('Validation layer: enabled' in result.stdout)==(expected_validation=='enabled'), mode
        manifest=json.loads((output/'capture_manifest.json').read_text())
        if quality=='multisample':assert manifest['rasterizationSamples']==manifest['snapshotRasterizationSamples']==4 and not manifest['multisampleFallback'],mode
        assert 'Allocator after unload: buffers=0 images=0' in result.stdout, mode
        data = json.loads((root / (mode + '-runtime.json')).read_text())
        assert not data['scriptErrors'] and not data['presentationErrors']
        results[mode] = np.asarray(Image.open(output / 'frame_000000.png').convert('RGB'), dtype=np.int16)
    crop = (slice(100, 140), slice(140, 180))
    if retention:
        mean = {name: float(rgb[crop].mean()) for name, rgb in results.items()}
        assert mean['zero'] + 1 < mean['part'] < mean['all'] - 1, mean
        assert np.abs(results['fixed'][crop] - results['all'][crop]).max() <= 1, mean
        summary = {'frames': len(results), 'retention': mean, 'validationErrors': 0, 'qualityMode': quality}
        (root / 'summary.json').write_text(json.dumps(summary, indent=2))
        print(json.dumps(summary))
        return
    transmitted = float(np.abs(results['hidden'][crop] - results['transmit'][crop]).mean())
    darkening = float((results['transmit'][crop] - results['dark'][crop]).mean())
    fallback = float(np.abs(results['transmit'] - results['fixed']).mean())
    assert transmitted < 1 and darkening > 10 and fallback < .1, (transmitted, darkening, fallback)
    border = (slice(100, 140), 159, 2)
    blue = {mode: float(results[mode][border].mean()) for mode in ('transmit', 'foreground', 'background')}
    for mode in ('foreground', 'background'):
        assert results[mode][100:140, 161, 2].mean() > blue['transmit'] + 10, mode
    assert blue['background'] > blue['transmit'] + 10, blue
    assert abs(blue['foreground'] - blue['transmit']) <= 1, blue
    summary = {'frames': len(results), 'edgeBlue': blue, 'qualityMode': quality, 'expectedValidation': expected_validation, 'transmissionDifference': transmitted, 'brightnessResponse': darkening,
        'fixedDescriptorCpuDifference': fallback, 'validationErrors': 0}
    (root / 'summary.json').write_text(json.dumps(summary, indent=2))
    print(json.dumps(summary))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable', required=True, type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--quality',choices=('existing','multisample'),default='existing')
    parser.add_argument('--expected-validation',choices=('enabled','disabled'),default='enabled')
    parser.add_argument('--retention', action='store_true')
    args = parser.parse_args()
    if args.output:
        run(args.executable, args.output.resolve(),args.quality,args.expected_validation,retention=args.retention)
    else:
        runs = engine_paths.ROOT / 'build/runs'
        runs.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='scene-refraction-', dir=runs) as temporary:
            run(args.executable, Path(temporary),args.quality,args.expected_validation,retention=args.retention)
