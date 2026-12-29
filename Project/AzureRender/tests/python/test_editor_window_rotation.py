"""Publish a 32-cabin window and verify its native scene transforms through a full turn."""
import engine_paths
import argparse
import base64
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess

from PIL import Image, ImageChops
from editor_test_host import EditorHost
from test_editor_reply_locales import click, component
from test_editor_story_choice import prepare, read, save, digest
from test_editor_story_timing import publish, shot

FIXTURE = engine_paths.ROOT/"tests/fixtures/window_motion"


def mesh(path, polygons, color):
    points = []
    for polygon in polygons:
        for i in range(1,len(polygon)-1):
            points.extend((polygon[0], polygon[i], polygon[i+1]))
    coords = [(x,y,0) for x,y in points]
    raw = b"".join(struct.pack("<3f",*p) for p in coords+[(0,0,1)]*len(coords))
    size = len(raw)//2
    save(path,dict(asset={"version":"2.0"},scene=0,scenes=[{"nodes":[0]}],nodes=[{"mesh":0}],
         buffers=[dict(byteLength=len(raw),uri="data:application/octet-stream;base64,"+base64.b64encode(raw).decode())],
         bufferViews=[dict(buffer=0,byteOffset=i*size,byteLength=size) for i in range(2)],
         accessors=[dict(bufferView=0,componentType=5126,type="VEC3",count=len(coords),
                         min=list(map(min,zip(*coords))),max=list(map(max,zip(*coords)))),
                    dict(bufferView=1,componentType=5126,type="VEC3",count=len(coords))],
         meshes=[dict(primitives=[dict(attributes={"POSITION":0,"NORMAL":1},material=0)])],
         materials=[dict(doubleSided=True,pbrMetallicRoughness=dict(baseColorFactor=[*color,1],metallicFactor=0,roughnessFactor=.9))]))


def node(name, resource, pos, parent=""):
    return dict(id=name,parentId=parent,resourceId=resource,components={
        "azure.transform":component("azure.transform",translation=pos),
        "azure.renderable":component("azure.renderable",visible=False)})


def base_project(root):
    project = prepare(root)
    cfg = read(project)
    cfg["runtime"]["input"].update(menu=[],toggle=[])
    save(project,cfg)
    assets=project.parent/"assets"
    (assets/"menu.rml").write_text('<rml><head><style>body {font-family:LatoLatin;} button {display:block;'
        'width:112px;height:22px;color:white;background-color:#354353;}</style></head><body>'
        '<button id="menu" data-action="menu">Windows</button><button id="toggle" data-action="toggle">Show / hide</button>'
        '</body></rml>',encoding="utf-8")
    level=read(assets/"menu.azurelevel")
    level["nodes"]=level["nodes"][:1]
    level["resources"]=[]
    return project,assets,level


def project_with_wheel(root):
    project,assets,level=base_project(root)
    def xy(radius, angle):
        return (radius*math.cos(angle), radius*math.sin(angle))
    shapes=[]
    for j in range(64):
        a,b=j*math.tau/64,(j+1)*math.tau/64
        shapes.append([xy(.77,a),xy(.81,a),xy(.81,b),xy(.77,b)])
        if j%4==0: shapes.append([(0,0),xy(.8,a-.015),xy(.8,a+.015)])
    mesh(assets/"wheel.gltf",shapes,(.15,.48,.55))
    cab=[[(-.04,-.02),(.04,-.02),(.034,-.09),(-.034,-.09)],[(0,.01),(.012,-.025),(-.012,-.025)]]
    mesh(assets/"cab.gltf",cab,(.86,.56,.16))
    mesh(assets/"lead.gltf",cab,(.88,.08,.10))
    for resource in ("wheel","cab","lead"):
        level["resources"].append(dict(id=resource,asset="assets:/"+resource+".gltf"))
    level["nodes"].append(node("wheel","wheel",[0,.8,-1]))
    for j in range(32):
        level["nodes"].append(node(f"cab-{j+1}","cab" if j else "lead",[*xy(.8,j*math.tau/32),.025],"wheel"))
    save(assets/"menu.azurelevel",level)
    return project,assets


def wait(frames):
    return dict(op="wait-frames",frames=frames,timeoutMs=60000)


def play(package,folder,profile,steps,frames):
    folder.mkdir()
    save(folder/"steps.json",dict(schemaVersion=1,steps=steps))
    cmd=[package/"bin/AzurePlayer.exe","--project",package/"game/project.azureproject","--resource-root",folder,
         "--save-root",profile,"--fixed-frame-step","--capture-fps","4","--smoke-frames",str(frames),
         "--width","640","--height","360","--validation-script",folder/"steps.json",
         "--validation-report",folder/"validation.json","--runtime-report",folder/"runtime.json"]
    with (folder/"player.log").open("wb") as log:
        subprocess.run(cmd,cwd=folder,stdout=log,stderr=subprocess.STDOUT,timeout=320,check=True)
    report=read(folder/"runtime.json")
    assert read(folder/"validation.json")["passed"] and not report["scriptErrors"] and not report["presentationErrors"]
    log=(folder/"player.log").read_text(encoding="utf-8")
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    return profile/("project-"+read(package/"game/project.azureproject")["id"].encode().hex())


def inspect_sample(slot,visit,label,period,expected=None):
    elapsed,angle,rows,visible=read(slot/f"save-wheel-{visit}-{label}.json")["payload"]
    if expected is not None: assert abs(elapsed-expected)<.018,(label,elapsed,expected)
    expected_angle=(elapsed*360/period)%360
    error=lambda a,b:abs((a-b+180)%360-180)
    assert error(angle,expected_angle)<.0001 and visible==(label!="off") and len(rows)==32
    max_error=0
    for j,(x,y,local) in enumerate(rows):
        a=j*math.tau/32
        assert math.dist((x,y),(.8*math.cos(a),.8*math.sin(a)))<1e-6
        max_error=max(max_error,error(angle+local,0))
    assert max_error<.0001
    x,y,local=rows[0]
    a=math.radians(angle)
    return dict(seconds=elapsed,wheelDegrees=angle,leadLocalDegrees=local,
                leadWorldOffset=[x*math.cos(a)-y*math.sin(a),x*math.sin(a)+y*math.cos(a)],
                cabins=len(rows),maxWorldTiltDegrees=max_error)


def route(package,folder,period,cold=False,profile=None):
    profile=profile or folder.parent/(folder.name+"-profile")
    prior_start=list(profile.glob("*/save-wheel-1-start.json"))
    previous_write=prior_start[0].stat().st_mtime_ns if prior_start else None
    steps=[wait(4),shot("hidden"),click("menu"),wait(2),click("toggle"),wait(2),shot("entered")]
    if not cold:
        steps.extend([wait(period-3),shot("quarter"),wait(period*3),shot("loop"),wait(12),click("toggle"),
                      wait(3),shot("off"),wait(7),click("toggle"),wait(2),shot("reentered")])
    slot=play(package,folder,profile,steps,55 if cold else period*4+80)
    if previous_write is not None:
        assert (slot/"save-wheel-1-start.json").stat().st_mtime_ns > previous_write
    output={"start":inspect_sample(slot,1,"start",period,0)}
    if not cold:
        for key,t in [("quarter",period/4),("before",period-.25),("boundary",period),("after",period+.25)]:
            output[key]=inspect_sample(slot,1,key,period,t)
        output["off"]=inspect_sample(slot,1,"off",period)
        assert output["off"]["seconds"]>period and output["off"]["wheelDegrees"]>1
        output["reentered"]=inspect_sample(slot,2,"start",period,0)
    def view(label):
        with Image.open(folder/"captures"/(label+".png")) as im:
            return im.convert("RGB").crop((150,15,625,350))
    assert ImageChops.difference(view("hidden"),view("entered")).getbbox()
    if not cold:
        assert not ImageChops.difference(view("hidden"),view("off")).getbbox()
        assert ImageChops.difference(view("entered"),view("quarter")).getbbox()
    return output


def verify_saved_edit(install, project, root, changed, undo):
    editor = install/"bin/AzureRender.exe"
    snapshot = root/"saved-edit"
    shutil.copytree(project.parent, snapshot, ignore=shutil.ignore_patterns(".azure"))
    with EditorHost(editor, snapshot/project.name, root/"save-period") as host:
        host.edit("node.select", id="observer")
        host.edit("component.field", type="azure.script", field="asset", value="assets:/short.lua")
        host.click("save")
    with EditorHost(editor, snapshot/project.name, root/"reopen-period") as host:
        reopened = publish(host, install, root/"reopened-package")
    for name in ("menu.azurelevel", "short.lua"):
        assert digest(reopened/"game/assets"/name) == digest(changed/"game/assets"/name)
    result = dict(editedAfterReopen=route(reopened,root/"play-reopened",24),
                  coldSameProfile=route(undo,root/"cold-same-profile",600,True,root/"play-undo-profile"),
                  reopenedManifest=digest(reopened/"game_manifest.json"))
    save(root/"reopened.json", result)


def run(install,root):
    root.mkdir(parents=True,exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"]=str(root)
    project,assets=project_with_wheel(root)
    original="local period = 600\n"+(FIXTURE/"wheel.lua").read_text(encoding="utf-8")
    short=original.replace("local period = 600","local period = 24")
    for file in ("wheel.lua","short.lua"): (assets/file).write_text(original,encoding="utf-8")
    editor=install/"bin/AzureRender.exe"
    with EditorHost(editor,project,root/"author") as host:
        host.edit("script.attach",node="observer",asset="assets:/wheel.lua")
        host.click("save")
    with EditorHost(editor,project,root/"reopen") as host:
        base=publish(host,install,root/"original")
        host.edit("script.write",path="assets:/short.lua",value=short)
        host.edit("node.select",id="observer")
        host.edit("component.field",type="azure.script",field="asset",value="assets:/short.lua")
        host.click("save")
        changed=publish(host,install,root/"edited")
        host.edit("history.undo")
        host.click("save")
    with EditorHost(editor,project,root/"undo-reopen") as host:
        undo=publish(host,install,root/"undo")
    assert digest(base/"game/assets/menu.azurelevel")==digest(undo/"game/assets/menu.azurelevel")!=digest(changed/"game/assets/menu.azurelevel")
    evidence={}
    for k,p,seconds in [("base",base,600),("edited",changed,24),("undo",undo,600)]:
        evidence[k]=route(p,root/("play-"+k),seconds)
    evidence["cold"]=route(undo,root/"cold",600,True)
    verify_saved_edit(install,project,root,changed,undo)
    save(root/"summary.json",dict(cases=evidence,editor=digest(editor),player=digest(install/"bin/AzurePlayer.exe"),
         manifests=[digest(p/"game_manifest.json") for p in (base,changed,undo)]))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for arg in ("install","output"):parser.add_argument("--"+arg,type=Path,required=True)
    a=parser.parse_args()
    run(a.install.resolve(),a.output.resolve())
