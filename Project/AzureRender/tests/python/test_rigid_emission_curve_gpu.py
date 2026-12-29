"""Check rigid emission keys and interpolation using an independent linear-light oracle."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct
import subprocess

import numpy as np
from PIL import Image

from cli.assets.bind_rigid_emission_curve import convert
from create_visibility_fixture import component, surface
from test_unlit_texture_layers_gpu import linear, png_uri


def run(player, output):
    assets=output/'assets'
    assets.mkdir(parents=True,exist_ok=False)
    source=assets/'source.gltf'
    surface(source,double_sided=True)
    model=json.loads(source.read_bytes())
    payload=base64.b64decode(model['buffers'][0]['uri'].split(',')[1])+struct.pack('<8f', *([.5]*8))
    model['buffers'][0]=dict(byteLength=len(payload),uri='data:application/octet-stream;base64,'+base64.b64encode(payload).decode())
    uv=len(model['accessors'])
    model['accessors'].append(dict(bufferView=len(model['bufferViews']),componentType=5126,count=4,type='VEC2'))
    model['bufferViews'].append(dict(buffer=0,byteOffset=len(payload)-32,byteLength=32))
    model['meshes'][0]['primitives'][0]['attributes']['TEXCOORD_0']=uv
    model['images']=[dict(uri=png_uri(np.full((1,1,4),255,dtype=np.uint8)))]
    model['textures']=[dict(source=0)]
    model['materials']=[dict(name='Glow',doubleSided=True,emissiveFactor=[1,1,1],emissiveTexture=dict(index=0),
        pbrMetallicRoughness=dict(baseColorFactor=[0,0,0,1]),extras={'azureRenderMaterial':{'schemaVersion':2,
        'class':'generic','features':['unlit-surface'],'surface':{'schemaVersion':1,'lighting':'unlit'}}})]
    source.write_text(json.dumps(model))
    start=np.array([.05,.4,.1]);end=np.array([.75,.05,.35])
    cfg=output/'curve.json'
    cfg.write_text(json.dumps(dict(schemaVersion=1,clip='glow',slot='name:Glow',keys=[[0,start.tolist()],[1,end.tolist()]])))
    digest=hashlib.sha256(source.read_bytes()).hexdigest()
    convert(source,cfg,assets/'animated.gltf')
    assert hashlib.sha256(source.read_bytes()).hexdigest()==digest
    (assets/'motion.json').write_text(json.dumps(dict(schemaVersion=1,initial='glow',
        states=[dict(name='glow',clip=0,loop=False)],transitions=[])))
    camera={'azure.transform':component('azure.transform',{'translation':[0,0,3]}),
            'azure.camera':component('azure.camera',dict(enabled=True,priority=1,fieldOfView=55))}
    actor={'azure.animator':dict(type='azure.animator',version=2,data=dict(asset='assets:/motion.json',state='glow'))}
    level=dict(schemaVersion=1,id='curve',sceneType='character',nodes=[dict(id='surface',resourceId='surface',components=actor),
        dict(id='camera',components=camera)],resources=[dict(id='surface',asset='assets:/animated.gltf')],lights=[],
        renderSettings=dict(schemaVersion=20,sceneLighting=True,skyIntensity=0,platform=False,background=False,
            stylized=False,silhouetteOutline=False,innerOutline=False,bloomEnabled=False,antiAliasing=0,
            exposure=0,toneMapping=False,saturation=1,contrast=1))
    (assets/'scene.azurelevel').write_text(json.dumps(level))
    project=output/'curve.azureproject'
    project.write_text(json.dumps(dict(schemaVersion=1,id='curve',name='Curve',mounts=[dict(name='assets',path='assets')],
                                      startupScene='assets:/scene.azurelevel')))
    records={}
    indexed=[]
    for name in ('indexed','fixed'):
        root=output/name
        root.mkdir()
        cmd=[str(player),'--project',str(project),'--width','96','--height','96','--capture-dir',str(root/'frames'),
             '--capture-frames','6','--capture-fps','4','--fixed-frame-step','--qa-camera','scene','--qa-light','scene']
        if name=='fixed':cmd+=['--disable-bindless','--disable-compute-skinning','--disable-parallel-recording']
        with (root/'player.log').open('w') as log:
            subprocess.run(cmd,cwd=root,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120)
        log=(root/'player.log').read_text(errors='replace')
        assert 'Allocator after unload: buffers=0 images=0' in log and 'SYNC-HAZARD' not in log and 'VUID-' not in log
        records[name]=[]
        for i in range(6):
            rgb=np.asarray(Image.open(root/'frames'/f'frame_{i:06d}.png').convert('RGB'))
            fraction=min(i/4,1)
            error=float(np.max(np.abs(linear(rgb[48,48])-(start*(1-fraction)+end*fraction))))
            assert error<=.008,(name,i,rgb[48,48],error)
            if name=='indexed':indexed.append(rgb)
            else:assert np.array_equal(rgb,indexed[i])
            records[name].append(dict(frame=i,rgb=rgb[48,48].tolist(),maximumLinearError=error))
    (output/'results.json').write_text(json.dumps(records,indent=2))
    print('Linear emission curve GPU checks passed',flush=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    run(args.executable.resolve(),args.output.resolve())
