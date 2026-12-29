"""Verify scene analytic fog through public scene, material and Player interfaces."""
import engine_paths
import argparse
import copy
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile

import numpy as np
from PIL import Image
from create_visibility_fixture import component, surface, pad_material_profile_index
from convert_material_semantics import complete_material_document
from test_unlit_texture_layers_gpu import profile, png_uri
from render_capture_layout import CAMERA_UNIFORM_BYTES, MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION
from fixtures.height_fog import (
    BAKED_HEIGHT_CASES, BAKED_HEIGHT_DIMS, CASES, CAMERA_REENTRY_OFFSETS,
    CAMERA_REENTRY_FRAMES, analytic_settings, transport, fixture_ray, bake_height_volume,
    frame_errors,
)


def run(player, output, validation, selected):
    output.mkdir(parents=True,exist_ok=False)
    dependencies=[player,Path(__file__),(engine_paths.TOOLS / 'create_visibility_fixture.py'),
                  (engine_paths.TOOLS / 'cli/assets/convert_material_semantics.py'),
                  Path(__file__).with_name('test_unlit_texture_layers_gpu.py'),
                  *sorted((player.parent/'shaders').glob('*.spv'))]
    fingerprint=lambda:{str(p.resolve()):hashlib.sha256(p.read_bytes()).hexdigest() for p in dependencies}
    frozen=fingerprint();records=[];images={};maximum=0
    for fixed in (False,True):
        for kind in selected or CASES:
            name=('fixed-' if fixed else 'indexed-')+kind
            root=output/name;assets=root/'assets';assets.mkdir(parents=True)
            surface(assets/'surface.gltf',double_sided=True)
            model=json.loads((assets/'surface.gltf').read_text())
            p=profile();p.update(fogMode='none' if kind=='none' else 'scene',tint=[.45,.25,.1,.5],
                blendTint=[0,0,0,0],softIntersection=dict(enabled=False,distance=1,bias=0),
                highlightExpansion=dict(threshold=1,gain=0))
            if kind=='additive':p['composite']='additive'
            model['images']=[dict(uri=png_uri(np.full((1,1,4),255,dtype=np.uint8)))]
            model['textures']=[dict(source=0)]
            model['materials']=[dict(name='FogSurface',alphaMode='BLEND',doubleSided=True,
                extras=dict(azureSlotId='surface',azureRenderMaterial=dict(schemaVersion=2,
                **{'class':'generic'},features=['unlit-surface','unlit-texture-layers'],surface=p)))]
            front=dict(id='surface',resourceId='surface',components={'azure.transform':component('azure.transform',dict(translation=[0,0,0]))})
            if kind=='document':
                image_id='11111111-1111-4111-8111-111111111111';material_id='22222222-2222-4222-8222-222222222222'
                Image.new('RGBA',(1,1),(255,255,255,255)).save(assets/'white.png')
                (assets/'white.png.azmeta').write_text(json.dumps(dict(schemaVersion=1,id=image_id,settings={},dependencies=[])))
                model['images'][0]=dict(uri='white.png')
                document=complete_material_document(model['materials'][0],model,{'0':image_id})
                (assets/'fog.azurematerial').write_text(json.dumps(document))
                (assets/'fog.azurematerial.azmeta').write_text(json.dumps(dict(schemaVersion=1,id=material_id,settings={},dependencies=[image_id])))
                front['materialSlots']={'surface':material_id}
                model['materials'][0]['extras']['azureRenderMaterial']['surface']=dict(p,fogMode='none')
            pad_material_profile_index(model)
            (assets/'surface.gltf').write_text(json.dumps(model))
            surface(assets/'rear.gltf',double_sided=True)
            rear=json.loads((assets/'rear.gltf').read_text())
            rear['materials']=[dict(pbrMetallicRoughness=dict(baseColorFactor=[.07,.09,.11,1]),
                extras=dict(azureRenderMaterial=dict(schemaVersion=2,**{'class':'generic'},features=['unlit-surface'],
                surface=dict(schemaVersion=1,lighting='unlit'))))]
            (assets/'rear.gltf').write_text(json.dumps(rear))
            size=256 if kind=='resize' else 128
            baked = kind in BAKED_HEIGHT_CASES
            moved = kind == 'baked-height-moved'
            camera_position = [.25, .125, 3.] if moved else [0., 0., 3.]
            camera=dict(id='camera',components={'azure.transform':component('azure.transform',dict(translation=camera_position)),
                'azure.camera':dict(type='azure.camera',version=2,data=dict(enabled=True,priority=1,fieldOfView=55,nearPlane=.1,farPlane=20))})
            moving = kind == 'camera-reentry'
            if moving:
                camera['components']['azure.script'] = component(
                    'azure.script', dict(asset='assets:/camera.lua', enabled=True))
                offsets = ', '.join(f'{{{x}, {y}, 3}}' for x, y in CAMERA_REENTRY_OFFSETS)
                (assets/'camera.lua').write_text(
                    f'local poses = {{{offsets}}}\nlocal step = 1\n'
                    "function update(dt)\n"
                    "    step = math.min(step + 1, #poses)\n"
                    "    self:set('azure.transform', 'translation', poses[step])\n"
                    "end\n", encoding='utf-8')
            if kind=='offset':camera['components']['azure.camera']['data'].update(projectionOffsetX=.23,projectionOffsetY=-.17)
            if kind=='orthographic':camera['components']['azure.camera']['data'].update(orthographic=True,orthographicHeight=2)
            view=dict(projection='orthographic' if kind=='orthographic' else 'perspective',position=camera_position.copy(),
                target=[camera_position[0],camera_position[1],2],up=[0,1,0],
                fieldOfViewRadians=math.radians(55),orthographicHeight=2 if kind=='orthographic' else 5,
                nearPlane=.1,farPlane=20,projectionOffset=[0,0])
            if kind=='offset':view['projectionOffset']=[.23,-.17]
            if moved:
                view['projectionOffset'] = [.11, -.09]
                camera['components']['azure.camera']['data'].update(projectionOffsetX=.11, projectionOffsetY=-.09)
            if kind=='camera-mismatch':view['position'][0]=.25
            projection=dict(schemaVersion=1,extent=[128,64 if kind=='aspect-mismatch' else 128],pixelOrigin='upper-left',
                framePhase=0,pixelCenterOffset=.5,jitterRadius=0,depthEncoding=[0,1,1],minimumViewDepth=4 if kind=='near' else 0,
                nearFadeWidth=2 if kind=='near' else .000001)
            if baked:
                projection['depthEncoding'] = [1., 1., 1/math.log2(9.)]
                if moved:
                    projection['pixelOrigin'] = 'lower-left'
            gradient=kind in ('gradient','resize')
            dims=(2,2,2) if gradient else (1,1,1)
            payload=bytearray()
            for z in range(dims[2]):
                for y in range(dims[1]):
                    for x in range(dims[0]):payload.extend(struct.pack('<4e',*(x*.125,y*.0625,.03125,.5) if gradient else (.03125,.0625,.125,.5)))
            volume = bake_height_volume(view, projection) if baked else b'AZFOG001'+struct.pack('<3I',*dims)+payload
            (assets/'view.azfog').write_bytes(volume)
            settings=dict(schemaVersion=20,sceneLighting=True,skyIntensity=0,platform=False,background=False,stylized=False,
                silhouetteOutline=False,innerOutline=False,bloomEnabled=False,antiAliasing=4 if kind.endswith('msaa') else 0,
                exposure=0,toneMapping=False,contrast=1,saturation=1)
            scene=dict(schemaVersion=1,id=name,sceneType='character',resources=[dict(id='surface',asset='assets:/surface.gltf'),dict(id='rear',asset='assets:/rear.gltf')],
                nodes=[front,camera,dict(id='rear',resourceId='rear',components={'azure.transform':component('azure.transform',dict(translation=[0,0,-2],scale=[10,10,10]))})],
                lights=[],renderSettings=settings)
            independent=kind in ('analytic-only','height-only','far-background')
            scene['viewFog']=dict(schemaVersion=2,asset='' if independent else 'assets:/view.azfog',enabled=True,projection=projection,captureView=None if independent else view,analytic=analytic_settings(kind))
            if kind.startswith('far-background'):
                scene['nodes']=[front,camera]
                settings.update(background=True,skyMode=2,skyColor=[.07,.09,.11],skyIntensity=1)
                scene['viewFog']['backgroundDepth']='far-plane'
            if baked:
                scene['viewFog']['schemaVersion'] = 1
                del scene['viewFog']['analytic']
            (assets/'scene.azurelevel').write_text(json.dumps(scene))
            project=root/'project.azureproject';project.write_text(json.dumps(dict(schemaVersion=1,id='view-fog',name='View fog GPU fixture',
                mounts=[dict(name='assets',path='assets')],startupScene='assets:/scene.azurelevel')))
            frame_count = CAMERA_REENTRY_FRAMES if moving else 1
            command=[str(player),'--project',str(project.resolve()),'--width',str(size),'--height',str(size),'--capture-dir',str((root/'frames').resolve()),
                '--capture-frames',str(frame_count),'--fixed-frame-step','--qa-camera','scene','--qa-light','scene']
            if moving:
                route = root/'route.json'
                route.write_text(json.dumps(dict(schemaVersion=1, actions=[])), encoding='utf-8')
                command += ['--capture-fps', '60', '--game-actions', str(route),
                            '--runtime-report', str(root/'runtime.json')]
            if fixed:command+=['--disable-bindless','--disable-compute-skinning','--disable-parallel-recording']
            (root/'command.json').write_text(json.dumps(command,indent=2))
            with (root/'player.log').open('w') as log:subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120,cwd=root)
            log=(root/'player.log').read_text(errors='replace')
            diagnostics=[json.loads(line) for line in (root/'captures/azureplayer.log.jsonl').read_text().splitlines()]
            assert any(row['message']=='Allocator after unload: buffers=0 images=0' for row in diagnostics),name
            assert not any(row['level']=='error' for row in diagnostics),name
            assert not re.search(r'VUID-|Validation (?:Error|Warning)|\[error\]',log),name
            if validation!='any':assert ('Validation layer: enabled' in log)==(validation=='enabled'),name
            manifest=json.loads((root/'frames/capture_manifest.json').read_text())
            if kind.endswith('msaa'):assert manifest['rasterizationSamples']==4 and manifest['snapshotRasterizationSamples']==4
            assert manifest['materialSurfaceProfileLayoutVersion']==MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION and manifest['cameraUniformBytes']==CAMERA_UNIFORM_BYTES,name
            expected_state='analytic-only' if independent else 'camera-mismatch' if kind=='camera-mismatch' else 'matched'
            assert manifest['viewFogAnalyticEnabled'] == (not baked), name
            assert manifest['viewFogFrameBytes']==336 and manifest['viewFogFrameLayoutVersion']==3,name
            assert manifest['viewFogMatch']==expected_state,(name,manifest['viewFogMatch'])
            pixels = np.stack([np.asarray(Image.open(root/'frames'/f'frame_{index:06}.png').convert('RGB'))
                               for index in range(frame_count)])
            cameras = [np.array(camera_position)]
            matched = [expected_state == 'matched' and not baked]
            if moving:
                runtime = json.loads((root/'runtime.json').read_text())
                assert runtime['activeScripts'] == 1, name
                assert not runtime['scriptErrors'] and not runtime['presentationErrors'], name
                observations = runtime['routeFrames']
                assert len(observations) == frame_count, name
                cameras = [np.array(frame['camera']) for frame in observations]
                # The fixed-step view interpolates from the previous simulation state.
                for index, (position, observation) in enumerate(zip(cameras, observations)):
                    step = min(max(index - 1, 0), len(CAMERA_REENTRY_OFFSETS) - 1)
                    offset = CAMERA_REENTRY_OFFSETS[step]
                    assert np.allclose(position, [*offset, 3.], rtol=0, atol=1e-6), (name, index, position, offset)
                    assert np.allclose(observation['target'], [*offset, 2.], rtol=0, atol=1e-6), (name, index)
                matched = [np.allclose(position, view['position'], rtol=0, atol=1e-4) for position in cameras]
                transitions = [row['message'] for row in diagnostics if row['message'].startswith('View fog: ')]
                assert transitions == ['View fog: matched', 'View fog: camera-mismatch', 'View fog: matched'], (name, transitions)
                assert np.array_equal(pixels[0], pixels[-1]), name
            errors = [frame_errors(frame, kind, view, position, volume)
                      for frame, position, volume in zip(pixels, cameras, matched)]
            if fixed:assert np.array_equal(pixels,images[kind]),name
            else:images[kind]=pixels
            record = dict(case=name, maximumLinearError=max(errors), viewMatch=expected_state)
            if baked:
                record.update(volumeDimensions=BAKED_HEIGHT_DIMS, volumeSHA256=hashlib.sha256(volume).hexdigest(),
                              position=camera_position, pixelOrigin=projection['pixelOrigin'])
            if moving:
                record.update(frameCount=frame_count, matchedFrames=[index for index, active in enumerate(matched) if active],
                              cameraPositions=[position.tolist() for position in cameras], frameLinearErrors=errors)
            maximum=max(maximum,*errors);records.append(record)
            print(name,'passed',flush=True)
    assert fingerprint()==frozen,'GPU test inputs changed during execution'
    report=dict(status='passed',cases=records,maximumLinearError=maximum,budget=.008,descriptorExact=True,inputFingerprints=frozen)
    (output/'report.json').write_text(json.dumps(report,indent=2));print('Scene fog checks:',len(records),'maximum linear error:',maximum)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path)
    parser.add_argument('--expected-validation',choices=('any','enabled','disabled'),default='any')
    parser.add_argument('--case',choices=CASES,action='append')
    args=parser.parse_args()
    if args.output:run(args.executable.resolve(),args.output.resolve(),args.expected_validation,args.case)
    else:
        with tempfile.TemporaryDirectory(prefix='view-fog-',dir=engine_paths.ROOT/'build/runs') as temporary:
            run(args.executable.resolve(),Path(temporary)/'check',args.expected_validation,args.case)
