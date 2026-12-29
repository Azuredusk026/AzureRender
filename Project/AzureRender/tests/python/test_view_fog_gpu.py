"""Verify captured-view fog through public scene, material and Player interfaces."""
import engine_paths
import argparse
import copy
import hashlib
import json
import math
from pathlib import Path
from gpu_capture_batch import ordered_captures
from gpu_capture_prefix import CapturePrefix
import os

import re
import struct
import subprocess
import tempfile

import numpy as np
from PIL import Image
from create_visibility_fixture import component, surface, pad_material_profile_index
from convert_material_semantics import complete_material_document
from test_unlit_texture_layers_gpu import profile, png_uri, linear
from render_capture_layout import CAMERA_UNIFORM_BYTES, MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION


CASES=('alpha','additive','none','disabled','absent','camera-mismatch','aspect-mismatch',
       'near','orthographic','gradient','resize','document','msaa',
       'object-shadow','object-shadow-additive','object-shadow-msaa','object-shadow-additive-msaa',
       'radiance-quarter','linear-display','linear-additive',
       'coplanar-alpha','coplanar-additive','coplanar-document','coplanar-msaa','coplanar-less')


def run(player, output, validation, selected, stage=0):
    output.mkdir(parents=True,exist_ok=False)
    dependencies=[player,Path(__file__),(engine_paths.TOOLS / 'create_visibility_fixture.py'),
                  (engine_paths.TOOLS / 'cli/assets/convert_material_semantics.py'),
                  Path(__file__).with_name('test_unlit_texture_layers_gpu.py'),
                  *sorted((player.parent/'shaders').glob('*.spv'))]
    fingerprint=lambda:{str(p.resolve()):hashlib.sha256(p.read_bytes()).hexdigest() for p in dependencies}
    frozen=fingerprint();records=[];images={};maximum=0
    workers=int(os.environ.get('AZURE_FOG_CAPTURE_WORKERS','1'))

    plan=[(fixed,kind) for fixed in (False,True) for kind in (selected or CASES)]
    names=[('fixed-' if fixed else 'indexed-')+kind for fixed,kind in plan]
    prefix=CapturePrefix(player,__file__,names,dict(validation=validation,workers=workers,diagnostics=True),stage)

    def capture(job):
        fixed,kind=job
        name=('fixed-' if fixed else 'indexed-')+kind
        additive='additive' in kind
        multisample='msaa' in kind
        object_shadow=kind.startswith('object-shadow')
        normalized=kind in ('radiance-quarter','linear-display','linear-additive')
        coplanar=kind.startswith('coplanar-')
        root=output/name;assets=root/'assets';assets.mkdir(parents=True)
        surface(assets/'surface.gltf',double_sided=True)
        model=json.loads((assets/'surface.gltf').read_text())
        p=profile();p.update(fogMode='none' if kind=='none' else 'scene',tint=[.45,.25,.1,.5],
            blendTint=[0,0,0,0],softIntersection=dict(enabled=False,distance=1,bias=0),
            highlightExpansion=dict(threshold=1,gain=0))
        if additive:p['composite']='additive'
        if coplanar:p['depthCompare']='less' if kind=='coplanar-less' else 'less-or-equal'
        model['images']=[dict(uri=png_uri(np.full((1,1,4),255,dtype=np.uint8)))]
        model['textures']=[dict(source=0)]
        model['materials']=[dict(name='FogSurface',alphaMode='BLEND',doubleSided=True,
            extras=dict(azureSlotId='surface',azureRenderMaterial=dict(schemaVersion=2,
            **{'class':'generic'},features=['unlit-surface','unlit-texture-layers'],surface=p)))]
        front=dict(id='surface',resourceId='surface',components={'azure.transform':component('azure.transform',dict(translation=[0,0,0]))})
        if normalized:model['materials'][0]['extras']['azureRenderMaterial']['radianceScale']=.25
        if kind=='linear-display':model['materials'][0]['extras']['azureRenderMaterial']['displayTransform']='linear'
        if object_shadow:
            front['components']['azure.object-shadow']=component('azure.object-shadow',dict(
                enabled=True,center=[0,0,0],halfExtents=[2,2,2],normalBias=.1,lightBias=.05,
                filterRadiusX=4,filterRadiusY=2,atlasPage=6))
        if kind in ('document','coplanar-document'):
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
        if kind=='linear-additive':rear['materials'][0]['extras']['azureRenderMaterial'].update(radianceScale=.25,displayTransform='linear')
        (assets/'rear.gltf').write_text(json.dumps(rear))
        size=256 if kind=='resize' else 128
        camera=dict(id='camera',components={'azure.transform':component('azure.transform',dict(translation=[0,0,3])),
            'azure.camera':dict(type='azure.camera',version=2,data=dict(enabled=True,priority=1,fieldOfView=55,nearPlane=.1,farPlane=20))})
        if kind=='orthographic':camera['components']['azure.camera']['data'].update(orthographic=True,orthographicHeight=2)
        view=dict(projection='orthographic' if kind=='orthographic' else 'perspective',position=[0,0,3],target=[0,0,2],up=[0,1,0],
            fieldOfViewRadians=math.radians(55),orthographicHeight=2 if kind=='orthographic' else 5,
            nearPlane=.1,farPlane=20,projectionOffset=[0,0])
        if kind=='camera-mismatch':view['position'][0]=.25
        projection=dict(schemaVersion=1,extent=[128,64 if kind=='aspect-mismatch' else 128],pixelOrigin='upper-left',
            framePhase=0,pixelCenterOffset=.5,jitterRadius=0,depthEncoding=[0,1,1],minimumViewDepth=4 if kind=='near' else 0,
            nearFadeWidth=2 if kind=='near' else .000001)
        gradient=kind in ('gradient','resize')
        dims=(2,2,2) if gradient else (1,1,1)
        payload=bytearray()
        for z in range(dims[2]):
            for y in range(dims[1]):
                for x in range(dims[0]):payload.extend(struct.pack('<4e',*(x*.125,y*.0625,.03125,.5) if gradient else (.03125,.0625,.125,.5)))
        (assets/'view.azfog').write_bytes(b'AZFOG001'+struct.pack('<3I',*dims)+payload)
        settings=dict(schemaVersion=20,sceneLighting=True,skyIntensity=0,platform=False,background=False,stylized=False,
            silhouetteOutline=False,innerOutline=False,bloomEnabled=False,antiAliasing=4 if multisample else 0,
            exposure=0,toneMapping=False,contrast=1,saturation=1)
        if kind in ('linear-display','linear-additive'):
            header=dict(schemaVersion=1,dimension=2,inputDomain='linear',outputDomain='linear',layout='strip-rgb',precision='float32-le',channels=4,width=4,height=2,
                source=dict(generator='azure.view-fog-display.fixture',generatorVersion=1,inputFingerprint='constant-rgb-003-005-008-v1',evidence=0))
            encoded=json.dumps(header,separators=(',',':')).encode()
            (assets/'display.azlut').write_bytes(b'AZLUT001'+struct.pack('<I',len(encoded))+encoded+struct.pack('<32f',*([.03,.05,.08,1]*8)))
            settings['gradeLut']=dict(schemaVersion=1,asset='assets:/display.azlut',exposureMultiplier=1)
        scene=dict(schemaVersion=1,id=name,sceneType='character',resources=[dict(id='surface',asset='assets:/surface.gltf'),dict(id='rear',asset='assets:/rear.gltf')],
            nodes=[front,camera,dict(id='rear',resourceId='rear',components={'azure.transform':component('azure.transform',dict(translation=[0,0,0 if coplanar else -2],scale=[10,10,10]))})],
            lights=[],renderSettings=settings)
        if kind!='absent':scene['viewFog']=dict(schemaVersion=1,asset='assets:/view.azfog',enabled=kind!='disabled',projection=projection,captureView=view)
        (assets/'scene.azurelevel').write_text(json.dumps(scene))
        project=root/'project.azureproject';project.write_text(json.dumps(dict(schemaVersion=1,id='view-fog',name='View fog GPU fixture',
            mounts=[dict(name='assets',path='assets')],startupScene='assets:/scene.azurelevel')))
        fresh=root
        root=prefix.folder(name,fresh)
        project=root/project.name
        command=[str(player),'--project',str(project.resolve()),'--width',str(size),'--height',str(size),'--capture-dir',str((root/'frames').resolve()),
            '--capture-frames','1','--fixed-frame-step','--qa-camera','scene','--qa-light','scene']
        if fixed:command+=['--disable-bindless','--disable-compute-skinning','--disable-parallel-recording']
        if name in prefix.rows:
            row=prefix.load(name,command)
            inputs=row['inputSha256']
            regenerated={p.relative_to(fresh).as_posix():hashlib.sha256(p.read_bytes()).hexdigest() for p in fresh.rglob('*') if p.is_file()}
            if regenerated!={k:v for k,v in inputs.items() if k!='command.json'}:
                raise ValueError('Fog case changed: '+name)
            exit_code=row['exitCode']
        else:
            (root/'command.json').write_text(json.dumps(command,indent=2))
            inputs={p.relative_to(root).as_posix():hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob('*') if p.is_file()} if stage else {}
            with (root/'player.log').open('w') as log:
                exit_code=subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120,cwd=root).returncode

        def validate():
            nonlocal maximum
            prefix.collect(name,root,command,inputs,exit_code)
            log=(root/'player.log').read_text(errors='replace')
            diagnostics=[json.loads(line) for line in (root/'captures/azureplayer.log.jsonl').read_text().splitlines()]
            assert any(row['message']=='Allocator after unload: buffers=0 images=0' for row in diagnostics),name
            assert not any(row['level']=='error' or row['subsystem']=='validation' and row['level']=='warning' for row in diagnostics),name
            assert not re.search(r'VUID-|Validation (?:Error|Warning)|SYNC-HAZARD|\[error\]',log,re.I),name
            if validation!='any':assert ('Validation layer: enabled' in log)==(validation=='enabled'),name
            manifest=json.loads((root/'frames/capture_manifest.json').read_text())
            if multisample:assert manifest['rasterizationSamples']==4 and manifest['snapshotRasterizationSamples']==4
            if object_shadow:assert manifest['objectShadowPrepared'] and manifest['objectShadowPages']==1,name
            assert manifest['materialSurfaceProfileLayoutVersion']==MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION and manifest['cameraUniformBytes']==CAMERA_UNIFORM_BYTES,name
            expected_state=kind if kind in ('camera-mismatch','aspect-mismatch') else 'disabled' if kind in ('absent','disabled') else 'matched'
            assert manifest['viewFogMatch']==expected_state,(name,manifest['viewFogMatch'])
            pixels=np.asarray(Image.open(root/'frames/frame_000000.png').convert('RGB'));errors=[]
            for x,y,covered in [(size//2,size//2,True),(size//2+4,size//2-4,True),(size//10,size//10,False)]:
                scatter=np.array([.03125,.0625,.125]);trans=.5
                if gradient:
                    uv=(np.floor((np.array([x,y])+.5)*128/size)+.5)/128
                    xy=np.clip(uv*2-.5,0,1);scatter=np.array([xy[0]*.125,xy[1]*.0625,.03125]).astype(np.float16).astype(float)
                active=kind not in ('disabled','absent','camera-mismatch','aspect-mismatch')
                def fog(color,depth,additive=False):
                    weight=np.clip((depth-projection['minimumViewDepth'])/projection['nearFadeWidth'],0,1) if active else 0
                    return color*(1+(trans-1)*weight)+(0 if additive else scatter*weight)
                expected=fog(np.array([.07,.09,.11])*(.25 if kind=='linear-additive' else 1),3 if coplanar else 5)
                if covered and kind!='coplanar-less':
                    raw_front=np.array([.45,.25,.1])*(.25 if normalized else 1)
                    front_color=raw_front if kind=='none' else fog(raw_front,3,additive)
                    expected=expected+front_color*.5 if additive else expected*.5+front_color*.5
                if kind=='linear-display':expected=expected*.5+np.array([.03,.05,.08])*.5 if covered else np.array([.03,.05,.08])
                actual=linear(pixels[y,x]);error=float(np.max(abs(actual-expected)));errors.append(error)
                assert error<=.008,(name,x,y,actual.tolist(),expected.tolist(),error)
            if fixed:assert np.array_equal(pixels,images[kind]),name
            else:images[kind]=pixels
            maximum=max(maximum,*errors);records.append(dict(case=name,maximumLinearError=max(errors),viewMatch=expected_state))
            print(name,'passed',flush=True)
        return validate

    jobs=plan[:stage] if stage else plan
    for validate in ordered_captures(jobs,capture,workers):
        validate()
    assert fingerprint()==frozen,'GPU test inputs changed during execution'
    prefix.finish(output,[row['case'] for row in records])
    report=dict(status='staged' if stage else 'passed',cases=records,maximumLinearError=maximum,budget=.008,descriptorExact=not stage,inputFingerprints=frozen)
    (output/'report.json').write_text(json.dumps(report,indent=2));print('View fog checks:',len(records),'maximum linear error:',maximum)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path)
    parser.add_argument('--expected-validation',choices=('any','enabled','disabled'),default='any')
    parser.add_argument('--case',choices=CASES,action='append')
    parser.add_argument('--stage-count',type=int,default=0)
    args=parser.parse_args()
    if args.stage_count and (not args.output or args.case):parser.error('--stage-count needs an output directory and the full suite')
    if args.case and os.getenv('AZURE_CAPTURE_PREFIX'):parser.error('A staged capture needs the full suite')
    if args.output:run(args.executable.resolve(),args.output.resolve(),args.expected_validation,args.case,args.stage_count)
    else:
        with tempfile.TemporaryDirectory(prefix='view-fog-',dir=engine_paths.ROOT/'build/runs') as temporary:
            run(args.executable.resolve(),Path(temporary)/'check',args.expected_validation,args.case)
