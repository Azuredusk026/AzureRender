"""Cubemap face, gradient and color-quantization controls."""
import base64
import json
import struct

import numpy as np

from .character_probe import prepare, linear


COLORS=np.array([[.8,.1,.2],[.1,.8,.3],[.2,.3,.8],
                 [.7,.5,.1],[.4,.1,.7],[.1,.6,.7]])
NORMALS=[[1,0,1],[-1,0,1],[0,1,1],[0,-1,1],[0,0,1],[1,0,0],[0,0,1]]
FACES=['px','nx','py','ny','pz','nz','projected-origin']
BUDGET=.004
GRADIENT_PIXELS=[(48,51),(79,54),(52,78),(76,75),(63,63)]


def linear_byte_interval(image):
    """Linear preimage of each rounded sRGB8 byte, with display endpoints."""
    encoded=image.astype(np.float64)
    return linear(np.clip(encoded-.5,0,255)),linear(np.clip(encoded+.5,0,255))


def observation_errors(image,wanted):
    lower,upper=linear_byte_interval(image)
    interval=np.maximum(np.maximum(lower-wanted,wanted-upper),0)
    encoded=np.where(wanted<=.0031308,wanted*12.92,
        1.055*np.maximum(wanted,0)**(1/2.4)-.055)
    expected_bytes=np.rint(np.clip(encoded,0,1)*255).astype(np.int16)
    return {'maximumDecodedCenterLinearError':float(abs(linear(image)-wanted).max()),
        'maximumQuantizationIntervalLinearError':float(interval.max()),
        'maximumOutputByteDelta':int(abs(image.astype(np.int16)-expected_bytes).max())}


def shaded_normal(face):
    normal=np.asarray(NORMALS[face],float);normal/=np.linalg.norm(normal)
    tangent=np.cross([0,1,0],normal);tangent/=np.linalg.norm(tangent)
    bitangent=np.cross(normal,tangent)
    # The authored RGBA8 texel decodes to a small positive X and Y offset.
    result=normal+(tangent+bitangent)/255
    return result/np.linalg.norm(result),tangent


def cube_face(direction):
    x,y,z=direction;axis=int(np.argmax(np.abs(direction)))
    face=axis*2+int(direction[axis]<0)
    uv=[[-z,-y],[z,-y],[x,z],[x,-z],[x,-y],[-x,-y]][face]
    return face,(np.asarray(uv)/abs(direction[axis])+1)*.5


def cube_direction(face,u,v):
    return np.asarray([[1,-v,-u],[-1,-v,u],[u,1,v],
                       [u,-1,-v],[u,-v,1],[-u,-v,-1]][face])


def expected_pixels(face,roughness):
    # Independent Vulkan seamless-cube reference, including the 1x1 face
    # footprint. Adjacent face colors contribute away from the exact axis.
    result=np.zeros((4,4,3));normal,_=shaded_normal(face)
    for iy,y in enumerate(range(62,66)):
        for ix,x in enumerate(range(62,66)):
            position=np.array([(2*(x+.5)/128-1)*3*np.tan(np.deg2rad(55)/2),
                -(2*(y+.5)/128-1)*3*np.tan(np.deg2rad(55)/2),0])
            view=np.array([0,0,3])-position;view/=np.linalg.norm(view)
            direction=2*np.dot(view,normal)*normal-view
            if face==6:
                far=np.where(direction>0,4,-4)
                distance=np.min((far-position)[abs(direction)>1e-8]/direction[abs(direction)>1e-8])
                direction=position+distance*direction-[0,0,8]
            selected,uv=cube_face(direction)
            lod=roughness*2;lo=int(lod);fraction=lod-lo
            for mip,weight in ((lo,1-fraction),(min(lo+1,2),fraction)):
                side=4>>mip;sx,sy=uv*side-.5;ax,ay=np.floor([sx,sy]).astype(int)
                fx,fy=sx-ax,sy-ay
                for dx,wx in ((0,1-fx),(1,fx)):
                    for dy,wy in ((0,1-fy),(1,fy)):
                        tx,ty=ax+dx,ay+dy
                        neighbor=selected
                        if not (0<=tx<side and 0<=ty<side):
                            neighbor,_=cube_face(cube_direction(selected,2*(tx+.5)/side-1,2*(ty+.5)/side-1))
                        result[iy,ix]+=COLORS[neighbor]*(.25,.5,1)[mip]*weight*wx*wy
    return result


def fixture(root,face,roughness):
    project=prepare(root,{'name':'cube-probe','material':'pbr'})
    asset=root/'assets/surface.gltf'
    model=json.loads(asset.read_text())
    model['materials'][0]['pbrMetallicRoughness'].update(
        baseColorFactor=[1,1,1,1],metallicFactor=1,roughnessFactor=roughness)
    binary=bytearray(base64.b64decode(model['buffers'][0]['uri'].split(',')[1]))
    normal=np.asarray(NORMALS[face],float);normal/=np.linalg.norm(normal)
    struct.pack_into('<12f',binary,48,*(normal.tolist()*4))
    _,tangent=shaded_normal(face)
    binary+=b'\0'*4+struct.pack('<16f',*((tangent.tolist()+[1])*4))
    model['buffers'][0]['byteLength']=len(binary)
    model['bufferViews'].append({'buffer':0,'byteOffset':112,'byteLength':64})
    model['accessors'].append({'bufferView':3,'componentType':5126,'count':4,'type':'VEC4'})
    model['meshes'][0]['primitives'][0]['attributes']['TANGENT']=3
    model['buffers'][0]['uri']='data:application/octet-stream;base64,'+base64.b64encode(binary).decode()
    asset.write_text(json.dumps(model))
    raw=bytearray(b'AZENV002'+struct.pack('<III',4,4,3))
    for mip,scale in enumerate((.25,.5,1)):
        size=4>>mip
        for color in COLORS:
            raw.extend(struct.pack('<4e',*(color*scale),1)*(size*size))
    (root/'assets/probe.azenv').write_bytes(raw)
    if face==6:
        path=root/'assets/scene.azurelevel';level=json.loads(path.read_text())
        level['reflectionProbe'].update(version=2,boxProjection=True,projectionOrigin=[0,0,8])
        path.write_text(json.dumps(level))
    return project
