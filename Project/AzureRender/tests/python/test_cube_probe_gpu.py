"""Verify authored cube faces, LODs and projection through real Player draws.

PNG observations use the linear preimage of rounded sRGB8 samples. Decoded
center errors and output byte differences remain available as diagnostics.
"""
import engine_paths
import argparse
import os
from gpu_capture_batch import ordered_captures
import base64
import hashlib
import io
import json
from pathlib import Path
import re
import struct
from gpu_capture_prefix import CapturePrefix
from project_capture import capture_project, temporary_captures

import numpy as np
from PIL import Image

from fixtures.character_probe import prepare, linear

from fixtures.cube_probe import (
    COLORS, NORMALS, FACES, BUDGET, GRADIENT_PIXELS, linear_byte_interval, observation_errors,
    shaded_normal, cube_face, cube_direction, expected_pixels, fixture,
)


def author_flat_normal(root):
    asset=root/'assets/surface.gltf'
    model=json.loads(asset.read_text())
    # Supply UVs as well as the tangent frame, so this is a textured glTF primitive.
    buffer=model['buffers'][0]
    binary=base64.b64decode(buffer['uri'].split(',')[1])
    uv=struct.pack('<8f',0,0,1,0,1,1,0,1)
    uv_view=len(model['bufferViews'])
    model['bufferViews'].append({'buffer':0,'byteOffset':len(binary),'byteLength':len(uv)})
    primitive=model['meshes'][0]['primitives'][0]
    primitive['attributes']['TEXCOORD_0']=len(model['accessors'])
    model['accessors'].append({'bufferView':uv_view,'componentType':5126,'count':4,'type':'VEC2'})
    buffer['byteLength']=len(binary)+len(uv)
    buffer['uri']='data:application/octet-stream;base64,'+base64.b64encode(binary+uv).decode()
    image=io.BytesIO()
    Image.new('RGBA',(1,1),(128,128,255,255)).save(image,format='PNG')
    model['images']=[{'uri':'data:image/png;base64,'+base64.b64encode(image.getvalue()).decode()}]
    model['textures']=[{'source':0}]
    model['materials'][0]['normalTexture']={'index':0}
    asset.write_text(json.dumps(model))


def case_definitions():
    cases=[{'name':f'{FACES[face]}-r{roughness}','face':face,'roughness':roughness}
           for roughness in (1,.5,.25) for face in range(7)]
    cases += [{'name':f'gradient-{FACES[face]}-r0.25','face':face,
               'roughness':.25,'gradient':True} for face in range(6)]
    cases.append({'name':'gradient-px-r0.25-rotated-z-90','face':0,
                  'roughness':.25,'gradient':True,'rotationDegrees':-90})
    return cases


def gradient_fixture(root,face,rotation_degrees=0):
    project=fixture(root,face,.25)
    raw=bytearray(b'AZENV002'+struct.pack('<III',4,4,3))
    for mip,scale in enumerate((.25,.5,1)):
        side=4>>mip
        for color in COLORS:
            for y in range(side):
                for x in range(side):
                    u,v=(x+.5)/side,(y+.5)/side
                    rgb=.04+color*.08+np.array([.55*u+.04*v,.03*u+.50*v,.22*u+.17*v])
                    raw.extend(struct.pack('<4e',*(rgb*scale),1))
    (root/'assets/probe.azenv').write_bytes(raw)
    if rotation_degrees:
        path=root/'assets/scene.azurelevel';level=json.loads(path.read_text())
        level['nodes'][0]['components']['azure.transform']['data']['rotation']=[0,0,rotation_degrees]
        path.write_text(json.dumps(level))
    return project


def read_cube_levels(path):
    # Decode the actual storage independently from the authored gradient.
    raw=path.read_bytes()
    assert raw[:8]==b'AZENV002','Expected a cube environment'
    width,height,count=struct.unpack_from('<III',raw,8)
    assert width==height and width>0 and count>0
    levels=[];offset=20
    for mip in range(count):
        side=max(1,width>>mip);values=6*side*side*4
        rgba=np.frombuffer(raw,dtype='<f2',count=values,offset=offset)
        levels.append(rgba.reshape(6,side,side,4)[...,:3].astype(np.float64))
        offset+=values*2
    assert offset==len(raw),'Unexpected cube payload length'
    return levels


def sample_cube_interior(direction,lod,levels):
    # These orientation cases deliberately keep both mip footprints inside
    # one face. The existing constant-face cases cover seamless edge taps.
    selected,uv=cube_face(direction)
    lo=int(np.floor(lod));fraction=lod-lo
    assert 0<=lo<len(levels)
    value=np.zeros(3);footprints=[]
    for mip,weight in ((lo,1-fraction),(min(lo+1,len(levels)-1),fraction)):
        if weight==0:continue
        face=levels[mip][selected];side=face.shape[0]
        sx,sy=uv*side-.5;ax,ay=np.floor([sx,sy]).astype(int)
        assert 0<=ax<side-1 and 0<=ay<side-1,'Gradient footprint reaches a cube seam'
        fx,fy=sx-ax,sy-ay
        sample=((1-fy)*((1-fx)*face[ay,ax]+fx*face[ay,ax+1])+
                fy*((1-fx)*face[ay+1,ax]+fx*face[ay+1,ax+1]))
        value+=sample*weight
        footprints.append({'mip':mip,'weight':weight,'side':side,
            'baseTexel':[int(ax),int(ay)],'fraction':[float(fx),float(fy)]})
    return value,{'face':selected,'uv':uv.tolist(),'footprints':footprints}


def gradient_expected(path,face,rotation_degrees=0):
    levels=read_cube_levels(path)
    # Scene Euler Z follows the engine's column-major transform convention.
    theta=np.deg2rad(rotation_degrees);c,s=np.cos(theta),np.sin(theta)
    rotation=np.array([[c,s,0],[-s,c,0],[0,0,1]])
    local_normal,tangent=shaded_normal(face)
    normal=rotation@local_normal
    result=[];samples=[]
    for x,y in GRADIENT_PIXELS:
        position=np.array([(2*(x+.5)/128-1)*3*np.tan(np.deg2rad(55)/2),
            -(2*(y+.5)/128-1)*3*np.tan(np.deg2rad(55)/2),0])
        view=np.array([0,0,3])-position;view/=np.linalg.norm(view)
        direction=2*np.dot(view,normal)*normal-view
        value,trace=sample_cube_interior(direction,.5,levels)
        result.append(value)
        samples.append({'pixel':[x,y],'worldPosition':position.tolist(),
            'direction':direction.tolist(),**trace})
    return np.asarray(result),{'rotationDegrees':[0,0,rotation_degrees],
        'worldShadedNormal':normal.tolist(),'worldTangent':(rotation@tangent).tolist(),
        'lod':.5,'samples':samples}


def case_expectation(root,case):
    inputs={name:hashlib.sha256((root/name).read_bytes()).hexdigest() for name in
        ('test.azureproject','assets/surface.gltf','assets/scene.azurelevel','assets/probe.azenv')}
    if case.get('gradient'):
        wanted,sampling=gradient_expected(root/'assets/probe.azenv',case['face'],case.get('rotationDegrees',0))
    else:
        wanted=expected_pixels(case['face'],case['roughness'])
        sampling={'pixels':[[x,y] for y in range(62,66) for x in range(62,66)],
                  'lod':case['roughness']*2,'rotationDegrees':[0,0,0]}
    sampling['normalSource']='RGBA8(128,128,255,255)'
    record={'schemaVersion':1,'case':case,'linearBudget':BUDGET,
        'reference':'software-cube-ray-bilinear-trilinear/1',
        'measurementModel':'sRGB8-quantization-preimage-linear-distance/1',
        'expectedLinearRgb':wanted.tolist(),'sampling':sampling,'inputs':inputs}
    (root/'expected.json').write_text(json.dumps(record,indent=2))
    (root/'input-summary.json').write_text(json.dumps({'schemaVersion':1,'case':case,
        'camera':{'position':[0,0,3],'fieldOfView':55,'resolution':[128,128]},
        'rendering':{'isolation':'reflection','metallic':1,'roughness':case['roughness'],
                     'toneMapping':False,'exposure':0},'sha256':inputs},indent=2))
    return record


def run(player, output, expected_validation='any', smoke=False, stage=0):
    output.mkdir(parents=True,exist_ok=False)
    report={'schemaVersion':1,'status':'running','linearBudget':BUDGET,
        'measurementModel':'sRGB8-quantization-preimage-linear-distance/1',
        'playerSha256':hashlib.sha256(player.read_bytes()).hexdigest(),
        'scriptSha256':hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'shaders':{p.name:hashlib.sha256(p.read_bytes()).hexdigest()
                   for p in (player.parent/'shaders').glob('*.spv')},
        'cases':[],'failures':[],
        'scope':'Public cube storage and sampling; native roughness/DFG parity is separate.'}
    pixels={}
    try:
        workers = int(os.environ.get('AZURE_CUBE_CAPTURE_WORKERS','1'))
        backends = ('indexed', 'fixed')
        cases = case_definitions()
        plan = [f"{backend}-{case['name']}" for backend in backends for case in cases]
        prefix = CapturePrefix(player, __file__, plan, dict(validation=expected_validation, workers=workers), stage)
        if prefix.enabled and smoke:
            raise ValueError('Staged cube captures require the full suite')
        for backend in backends:
            def capture(case):
                name=f"{backend}-{case['name']}"
                root=output/name
                if case.get('gradient'):
                    project=gradient_fixture(root,case['face'],case.get('rotationDegrees',0))
                else:
                    project=fixture(root,case['face'],case['roughness'])
                author_flat_normal(root)
                expected=case_expectation(root,case)
                command=[str(player.resolve()),'--project',str(project.resolve()),
                    '--width','128','--height','128','--capture-dir',str(root/'frames'),
                    '--capture-frames','1','--fixed-frame-step','--qa-camera','scene',
                    '--qa-light','scene','--qa-isolation','reflection',
                    '--runtime-report',str(root/'runtime.json')]
                if backend=='fixed':command+=['--disable-bindless','--disable-compute-skinning','--disable-parallel-recording']
                root, command, code, log = capture_project(prefix, root, command, timeout=120)
                if name not in prefix.rows:
                    (root / 'command.json').write_text(json.dumps(command, indent=2))
                return case, name, root, expected, code, log

            jobs = cases[:1] if smoke else cases
            if stage:
                jobs = jobs[:max(0, stage - len(report['cases']))]
            # Prefix entries must be collected in plan order.
            for case, name, root, expected, code, log in ordered_captures(jobs, capture, 1 if stage else workers):
                assert code == 0, (name, 'Player failure; see player.log')
                assert not re.search(r'VUID-|Validation (?:Error|Warning)|\[error\]',log),name
                assert 'Allocator after unload: buffers=0 images=0' in log,name
                assert f'Character texture access: {backend}' in log,name
                validation='Validation layer: enabled' in log
                if expected_validation!='any':assert validation==(expected_validation=='enabled'),name
                runtime=json.loads((root/'runtime.json').read_text())
                assert not runtime['scriptErrors'] and not runtime['presentationErrors'],name
                assert expected['inputs']=={key:hashlib.sha256((root/key).read_bytes()).hexdigest()
                    for key in expected['inputs']},'Cube fixture changed during capture'
                path=root/'frames/frame_000000.png'
                image=np.asarray(Image.open(path).convert('RGB'));pixels[name]=image
                if case.get('gradient'):
                    observed=np.array([image[y,x] for x,y in GRADIENT_PIXELS])
                else:
                    observed=image[62:66,62:66]
                value=linear(observed);wanted=np.asarray(expected['expectedLinearRgb'])
                metrics=observation_errors(observed,wanted)
                error=metrics['maximumQuantizationIntervalLinearError']
                report['cases'].append({'name':name,'case':case,
                    'expectedLinearRgb':wanted.reshape(-1,3).mean(axis=0).tolist(),
                    'meanLinearRgb':value.reshape(-1,3).mean(axis=0).tolist(),'maximumLinearError':error,
                    'inputs':expected['inputs'],'expectedSha256':hashlib.sha256((root/'expected.json').read_bytes()).hexdigest(),
                    **metrics,
                    'validationEnabled':validation,'imageSha256':hashlib.sha256(path.read_bytes()).hexdigest()})
                if error>BUDGET:report['failures'].append(name+': face or authored LOD mismatch')
                if smoke:
                    report['status']='smoke-passed' if not report['failures'] else 'failed'
                    assert not report['failures'],report['failures']
                    return
        if not stage:
            report['backendMaximumByteDelta'] = max(
                int(abs(pixels[k].astype(int) - pixels[k.replace('indexed-', 'fixed-')].astype(int)).max())
                for k in pixels if k.startswith('indexed-'))
            assert report['backendMaximumByteDelta'] <= 1, 'descriptor output mismatch'
        assert report['playerSha256']==hashlib.sha256(player.read_bytes()).hexdigest(),'Player changed during capture'
        assert report['scriptSha256']==hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),'Cube check changed during capture'
        assert report['shaders']=={p.name:hashlib.sha256(p.read_bytes()).hexdigest()
            for p in (player.parent/'shaders').glob('*.spv')},'Shaders changed during capture'
        assert not report['failures'],report['failures']
        prefix.finish(output, [case['name'] for case in report['cases']])
        if prefix.enabled:
            report['preCaptured'] = len(prefix.rows)
        report['status'] = 'staged' if stage else 'passed'
    except Exception as error:
        report.update(status='failed',error=str(error));raise
    finally:
        (output/'summary.json').write_text(json.dumps(report,indent=2))
    print(json.dumps({'status':report['status'],'captures':len(report['cases']),
        'maximumLinearError':max(c['maximumLinearError'] for c in report['cases'])}))


if __name__=='__main__':
    parser=argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable',type=Path,required=True)
    parser.add_argument('--output',type=Path)
    parser.add_argument('--expected-validation',choices=('any','enabled','disabled'),default='any')
    parser.add_argument('--smoke',action='store_true')
    parser.add_argument('--stage-count', type=int, default=0)
    args = parser.parse_args()
    if args.stage_count and (not args.output or args.smoke):
        parser.error('--stage-count needs an output directory and the full suite')
    if args.output:
        run(args.executable, args.output.resolve(), args.expected_validation, args.smoke, args.stage_count)
    else:
        with temporary_captures('cube-probe-') as folder:
            run(args.executable, Path(folder) / 'capture', args.expected_validation, args.smoke)
