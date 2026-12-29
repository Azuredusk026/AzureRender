
"""Exercise each independent flow, temporal sampling and an opaque foreground."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
from pathlib import Path
import base64
import io
import json
import os
import re
import struct
import subprocess

import numpy as np
from PIL import Image

from create_visibility_fixture import surface


def write(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")) + "\n", encoding="utf-8")


def read(path):
    return json.loads(path.read_bytes())

def image_uri(pixels):
    raw=io.BytesIO()
    Image.fromarray(pixels.astype(np.uint8),"RGBA").save(raw,format="PNG")
    return {"uri":"data:image/png;base64,"+base64.b64encode(raw.getvalue()).decode("ascii")}

def texture_set(item,*images):
    item["images"]=[image_uri(value) for value in images]
    item["textures"]=[{"source":index} for index in range(len(images))]
    mesh = item["meshes"][0]["primitives"][0]
    assert "TEXCOORD_0" not in mesh["attributes"]
    buffer = item["buffers"][0]
    header, encoded = buffer["uri"].split(",", 1)
    data = base64.b64decode(encoded)
    coordinates = struct.pack("<8f", 0, 1, 1, 1, 1, 0, 0, 0)
    mesh["attributes"]["TEXCOORD_0"] = len(item["accessors"])
    item["accessors"].append({"bufferView": len(item["bufferViews"]), "componentType": 5126,
                              "count": 4, "type": "VEC2"})
    item["bufferViews"].append({"buffer": 0, "byteOffset": len(data), "byteLength": len(coordinates)})
    buffer.update(byteLength=len(data) + len(coordinates),
                  uri=header + "," + base64.b64encode(data + coordinates).decode("ascii"))

def component(kind, **args):
    return {"type":kind,"version":1,"data":args}

def run(player, resources, root):
    assets = root / "assets"
    assets.mkdir(parents=True, exist_ok=False)
    surface(assets/"rear.gltf",double_sided=True)
    rear=read(assets/"rear.gltf")
    xx,yy=np.meshgrid(np.arange(128),np.arange(128))
    checker=np.ones((128,128,4),dtype=np.uint8)*255
    mask=((xx//4+yy//6)&1)==0
    checker[mask,:3]=[220,45,35]
    checker[~mask,:3]=[20,120,210]
    texture_set(rear,checker)
    rear["materials"][0].update(extras={"azureRenderMaterial":{"schemaVersion":2,"class":"generic","features":["unlit-surface"],
        "surface":{"schemaVersion":1,"lighting":"unlit"}}},
        pbrMetallicRoughness={"baseColorTexture":{"index":0},"metallicFactor":0,"roughnessFactor":1})
    write(assets/"rear.gltf",rear)
    solid=read(assets/"rear.gltf")
    solid["materials"][0]["pbrMetallicRoughness"]={"baseColorFactor":[.1,.9,.15,1],"metallicFactor":0,"roughnessFactor":1}
    write(assets/"foreground.gltf",solid)

    surface(assets/"glass.gltf",double_sided=True,alpha=True)
    glass=read(assets/"glass.gltf")
    textures=[]
    for wave in ((np.sin(xx*np.pi/4)+1)*127.5,(np.cos(yy*np.pi/3)+1)*127.5):
        pixels=np.ones((128,128,4),dtype=np.uint8)*255
        pixels[:,:,:3]=wave[...,None]
        textures.append(pixels)
    texture_set(glass,*textures)
    material=glass["materials"][0]
    material["pbrMetallicRoughness"].update(baseColorFactor=[0,0,0,.72],metallicFactor=0,roughnessFactor=1)
    level={"schemaVersion":1,"id":"glass-flow-fixture","sceneType":"character","lights":[],
        "renderSettings":{"sceneLighting":True,"bloomEnabled":False,"antiAliasing":0,
          "skyIntensity":0,"skyMode":2,"skyColor":[0,0,0],"platform":False,"silhouetteOutline":False,
          "innerOutline":False,"stylized":False,"exposure":0,"contrast":1},
        "resources":[{"id":label,"asset":"assets:/"+label+".gltf"} for label in ("rear","glass","foreground")],
        "nodes":[{"id":label,"resourceId":label,"components":{
          "azure.transform":component("azure.transform",translation=position,scale=scale)}}
          for label,position,scale in (("rear",[0,0,-1],[4,4,4]),("glass",[0,0,0],[2,2,2]),
                                       ("foreground",[0,0,.5],[.44,.44,.44]))]}
    level["nodes"].append({"id":"camera","components":{
        "azure.transform":component("azure.transform",translation=[0,0,3]),
        "azure.camera":component("azure.camera",enabled=True,priority=1,fieldOfView=55)}})
    write(assets/"scene.azurelevel",level)
    write(root/"project.azureproject",{"schemaVersion":1,"id":"glass-flow-fixture","name":"Glass flow fixture",
        "mounts":[{"name":"assets","path":"assets"}],"startupScene":"assets:/scene.azurelevel"})
    env=dict(os.environ,PATH=str(player.parent)+os.pathsep+os.environ["PATH"])
    production_sources={}
    for name,x,y in (("still",[0,0],[0,0]),("primary",[.16,0],[0,0]),
                     ("secondary",[0,0],[0,.22]),("both",[.16,0],[0,.22])):
        profile={"texture":0,"uvTransform":[2,2,0,0],"contribution":.8,"brightness":1,"distortionStrength":.045,
                 "flow":{"texture":1,"primaryVelocity":x,"secondaryVelocity":y,"secondaryStrength":.75}}
        material["extras"]={"azureRenderMaterial":{"schemaVersion":2,"class":"generic",
                           "features":["scene-refraction"],"sceneRefraction":profile}}
        write(assets/"glass.gltf",glass)
        variant=root/name
        variant.mkdir()
        with (variant/"player.log").open("wb") as trace:
            args=[player,"--project",root/"project.azureproject","--resource-root",resources,
                  "--save-root",variant/"profile","--width","384","--height","256","--capture-dir",variant/"images",
                  "--capture-fps","16","--capture-frames","13","--runtime-report",variant/"report.json"]
            subprocess.run(args,cwd=variant,stdout=trace,stderr=subprocess.STDOUT,env=env,check=True,timeout=75)
        text=(variant/"player.log").read_text(encoding="utf-8",errors="replace")
        assert not re.search(r"VUID-|Validation Error|\[error\]|\[warning\]\[(?:script|presentation)\]",text),name
        assert "Allocator after unload: buffers=0 images=0" in text
        pictures=sorted((variant/"images").glob("frame_*.png"))
        assert len(pictures)==13
        production_sources[name] = []
        for path in (pictures[0], pictures[-1]):
            with Image.open(path) as capture:
                production_sources[name].append(np.asarray(capture.convert("RGB"), dtype=np.int16))

    mid=np.s_[110:145,175:208]
    pane=np.s_[61:190,120:162]
    metrics={}
    for name,(begin,end) in production_sources.items():
        difference=np.max(np.abs(end-begin),axis=2)
        pane_pixels=int(np.count_nonzero(difference[pane]>6))
        foreground_pixels=int(np.count_nonzero(difference[mid]>6))
        assert foreground_pixels==0,(name,foreground_pixels)
        if name=="still":
            assert pane_pixels==0
        else:
            assert pane_pixels>60,(name,pane_pixels)
        metrics[name]={"temporalPanePixelsOver6":pane_pixels,"foregroundPixelsOver6":foreground_pixels}
    assert not np.array_equal(production_sources["primary"][1][pane],production_sources["secondary"][1][pane])
    write(root/"glass-flow-proof.json",{"extent":[384,256],"fixedFps":16,"framesPerVariant":13,
        "foreground":[175,110,208,145],"visiblePane":[120,61,162,190],"variants":metrics})
    print("ROOM351_SECOND_GLASS",metrics)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", required=True, type=Path)
    parser.add_argument("--resource-root", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    run(args.executable.resolve(), args.resource_root.resolve(), args.output.resolve())
