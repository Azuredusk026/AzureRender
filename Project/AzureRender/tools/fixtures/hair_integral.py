"""Vary receiver, source and ramp sampling independently for the hair integral."""
import base64
import json
import struct

import numpy as np
from PIL import Image

from . import projected_hair as hair


def fixture(folder,coupled,integrated,line_diffuse=False,incident=False,composed=False):
    case=hair.cases()[0];case['name']='pixel-integral';project,_=hair.prepare(case,folder)
    path=folder/'assets/panels.gltf';asset=json.loads(path.read_text())
    blob=bytearray(base64.b64decode(asset['buffers'][0]['uri'].split(',',1)[1]))
    y,x=np.mgrid[:512,:512]
    parameters=np.zeros((512,512,4),dtype=np.uint8)
    parameters[:,:,0]=128 if not coupled else np.clip(128+24*np.sin(x*.12+y*.07),0,255)
    parameters[:,:,1]=np.where(((x//3+y//5)%2)==0,48,240)
    parameters[:,:,3]=np.where((x//7+y//4)%2,96,192) if coupled else 0
    normals=np.full((512,512,4),128,dtype=np.uint8)
    if coupled:
        normals[:,:,2]=128+np.rint(24*np.sin(x*.09+y*.04)).astype(np.int16)
        normals[:,:,3]=128+np.rint(20*np.cos(y*.1)).astype(np.int16)
    if incident or composed:
        normals[:,:,0]=128+np.rint(76*np.sin(x*.09+y*.03)).astype(np.int16)
        normals[:,:,1]=128+np.rint(72*np.cos(y*.1-x*.05)).astype(np.int16)
    if composed:parameters[:,:,2]=np.where(parameters[:,:,1]>128,240,64)
    def texture(pixels):
        image=len(asset['images']);asset['images'].append({'uri':hair.image_uri(Image.fromarray(pixels,'RGBA'))})
        index=len(asset['textures']);asset['textures'].append({'source':image});return index
    parameter=texture(parameters);normal=texture(normals)
    stripe=np.zeros((512,512,4),dtype=np.uint8);stripe[:,:,:3]=np.where((x%11)<5,32,224)[:,:,None];stripe[:,:,3]=255
    line=texture(stripe)
    diffuse=texture(np.full((1,2,4),255,dtype=np.uint8))
    for primitive in asset['meshes'][0]['primitives']:
        accessor=asset['accessors'][primitive['attributes']['TEXCOORD_0']];view=asset['bufferViews'][accessor['bufferView']]
        offset=view.get('byteOffset',0)+accessor.get('byteOffset',0)
        struct.pack_into('<8f',blob,offset,0,0,1,0,1,1,0,1)
    asset['buffers'][0]['uri']='data:application/octet-stream;base64,'+base64.b64encode(blob).decode()
    for material in asset['materials']:
        profile=material['extras']['azureRenderMaterial'];profile['hair']['dataTexture']=normal
        p=profile['hair']['projectedRamp'];p['parameterTexture']=parameter
        p['specularNormalScale']=1 if coupled else 0
        p['secondaryRange']=.5;p['secondaryColor']=[.6,.2,.3]
        if integrated:profile['features'].append('hair-pixel-integral')
        if coupled:p['line']={'schemaVersion':1,'texture':line,'frequency':80,'strandShift':.4,'range':.95,
            'depth':.22,'alternation':1,'saturation':1.5,'uvTransform':[1,1,0,0]}
        if line_diffuse or incident or composed:
            p['surfaceResponse']='strand-diffuse'
            profile['features'].append('diffuse-ramp');profile['diffuseRamp']={'schemaVersion':1,'texture':diffuse}
            p['lighting']={'schemaVersion':1,'shadowBrightness':1,'shadowSaturation':1,'shadowScale':1,
                'ambientColor':[0,0,0] if incident else [.02,.02,.02],'mainColor':[0,0,0] if incident else [1,1,1]}
        if line_diffuse:
            p['line']['diffuseTarget']='main-and-ambient';p['line']['range']=1;p['line']['depth']=.8
        if incident or composed:p['surfaceNormalScale']=1
    path.write_text(json.dumps(asset))
    if line_diffuse or incident or composed:
        level=folder/'assets/scene.azurelevel';document=json.loads(level.read_text())
        document['renderSettings']['nprLighting']={'schemaVersion':1,'enabled':True}
        if incident:
            document['nodes'].append({'id':'local','components':{'azure.transform':{'type':'azure.transform','version':1,'data':{'translation':[0,.16,4]}}}})
            document['lights'].append({'id':'local','nodeId':'local','color':[.4,.7,1],'intensity':16,'radius':10,'enabled':True,
                'shape':{'type':'point','falloff':'smooth-inverse-square','characterResponse':{'schemaVersion':1,'diffuseFloor':.25,'compression':1}}})
        level.write_text(json.dumps(document))
    return project
