"""Publish independently authored ordinary replies and verify voice/face bindings through undo."""
import engine_paths
import argparse
import base64
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import wave

from PIL import Image, ImageChops
from editor_test_host import EditorHost
from test_editor_reply_locales import component, click
from test_editor_story_choice import digest, prepare, read, save
from test_editor_story_timing import publish, wait, shot

ENGINE = engine_paths.ROOT
FIXTURE = ENGINE/"tests/fixtures/reply_face"
REV = "c861566"
CATALOG = [dict(id="paper",group="clickheroine_normal_005",expression=1,label="Paper"),
           dict(id="ink",group="clickheroine_normal_009",expression=4,label="Ink")]


def pinned(path):
    return subprocess.check_output(["git","-C",str(ENGINE),"show",f"{REV}:Project/AzureRender/{path}"]).decode("utf-8")


def puppet(path):
    rig = read(ENGINE/"assets_public/gameplay/assets/hero.gltf")
    blob = bytearray(base64.b64decode(rig["buffers"][0]["uri"].split(",")[1]))
    def accessor(rows, kind, integer=False):
        while len(blob)%4:
            blob.append(0)
        offset=len(blob)
        for row in rows:
            blob.extend(struct.pack("<"+("H" if integer else "f")*len(row),*row))
        view=len(rig["bufferViews"])
        rig["bufferViews"].append(dict(buffer=0,byteOffset=offset,byteLength=len(blob)-offset))
        idx=len(rig["accessors"])
        rig["accessors"].append(dict(bufferView=view,componentType=5123 if integer else 5126,count=len(rows),
                                     type=kind,min=list(map(min,zip(*rows))),max=list(map(max,zip(*rows)))))
        return idx
    # An independent paper owl, with separate deformable brows and beak.
    parts=[]
    rig["materials"]=[]
    def part(cx,cy,rx,ry,z,rgb,shape="oval",motion=""):
        poly = ([(-1,.5),(1,.5),(0,-1)] if shape=="triangle" else
                [(math.cos(i*math.tau/28),math.sin(i*math.tau/28)) for i in range(28)])
        vertices=[]
        for i,point in enumerate(poly):
            vertices.extend([(0,0),point,poly[(i+1)%len(poly)]])
        positions=[(cx+rx*x,cy+ry*y,z) for x,y in vertices]
        attr=dict(POSITION=accessor(positions,"VEC3"),NORMAL=accessor([(0,0,1)]*len(vertices),"VEC3"),
                  JOINTS_0=accessor([(0,0,0,0)]*len(vertices),"VEC4",True),
                  WEIGHTS_0=accessor([(1,0,0,0)]*len(vertices),"VEC4"))
        brow=[(0,.15+.08*x if motion=="brow" else 0,0) for x,y in vertices]
        jaw=[(0,-.22*(1-y)/2 if motion=="jaw" else 0,0) for x,y in vertices]
        material=len(rig["materials"])
        rig["materials"].append(dict(doubleSided=True,pbrMetallicRoughness=dict(baseColorFactor=[*rgb,1],
                                      metallicFactor=0,roughnessFactor=.9)))
        parts.append(dict(attributes=attr,material=material,targets=[
            dict(POSITION=accessor(brow,"VEC3")),dict(POSITION=accessor(jaw,"VEC3"))]))
    part(0,0,.64,.72,0,(.22,.53,.64))
    for x in (-.24,.24):
        part(x,.18,.20,.21,.025,(.95,.87,.64))
        part(x,.18,.09,.11,.045,(.08,.10,.14))
        part(x,.40,.18,.045,.065,(.12,.21,.25),motion="brow")
    part(0,-.09,.16,.15,.085,(.93,.43,.15),"triangle","jaw")
    rig["meshes"]=[dict(name="PaperOwl",weights=[0,0],extras=dict(targetNames=["Brow","Beak"]),primitives=parts)]
    rig["nodes"][1]["name"]="Owl"
    for animation in rig["animations"]:
        for channel in animation["channels"]:
            if channel["target"]["path"]=="translation":
                sampler=animation["samplers"][channel["sampler"]]
                count=rig["accessors"][sampler["input"]]["count"]
                sampler["output"]=accessor([(0,0,0)]*count,"VEC3")
    rig["animations"]=rig["animations"][:1]
    rig["buffers"][0]=dict(byteLength=len(blob),uri="data:application/octet-stream;base64,"+
                         base64.b64encode(blob).decode("ascii"))
    save(path,rig)


def prepare_project(root, rows):
    project=prepare(root)
    assets=project.parent/"assets"
    cfg=read(project)
    cfg["runtime"]["input"]["room-voice-talk"]=[]
    save(project,cfg)
    puppet(assets/"owl.gltf")
    save(assets/"owl.json",dict(schemaVersion=1,initial="rest",states=[dict(name="rest",clip=0,loop=True)],transitions=[]))
    level=read(assets/"menu.azurelevel")
    level["resources"].append(dict(id="owl",asset="assets:/owl.gltf"))
    actor=level["nodes"][1]
    actor.update(id="puppet",resourceId="owl")
    actor["components"]["azure.transform"]=component("azure.transform",translation=[0,.65,-1],scale=[1.1,1.1,1.1])
    actor["components"]["azure.animator"]=component("azure.animator",asset="assets:/owl.json",state="rest")
    durations={}
    for name in ("paper","ink","retake"):
        path=assets/(name+".wav")
        shutil.copyfile(FIXTURE/path.name,path)
        with wave.open(str(path),"rb") as audio:
            durations["assets:/"+path.name]=f"{audio.getnframes()} / {audio.getframerate()}"
    def audio_node(name, asset):
        return dict(id=name,resourceId="",components={
            "azure.transform":component("azure.transform"),"azure.audio-source":component("azure.audio-source",
            asset=asset,loop=False,autoplay=False)})
    level["nodes"].append(audio_node("room-voice",""))
    for row in rows:
        level["nodes"].append(audio_node(row["id"],"assets:/"+row.get("recording",row["id"])+".wav"))
    save(assets/"menu.azurelevel",level)
    (assets/"menu.rml").write_text('<rml><head><style>body {font-family:LatoLatin;color:white;} '
        'button,div {background-color:#243144;width:150px;}</style></head><body>'
        '<button id="room-voice-talk" data-action="room-voice-talk">Talk to Owl</button>'
        '<div id="room-voice-caption"><span id="room-voice-line"></span></div></body></rml>',encoding="utf-8")
    duration_table=", ".join(f'["{name}"]={amount}' for name,amount in durations.items())
    lines=[f'{{id="{r["id"]}",label="{r["label"]}",expression={r["expression"]},delay=0,hold=1,mouth=true}}' for r in rows]
    curves=pinned("examples/npr-room/assets/story-face.lua").split("local function story_gaze(",1)[0]
    script=("local responses\nlocal durations={"+duration_table+"}\nlocal catalog={"+",\n".join(lines)+"}\n"+
            curves+pinned("examples/npr-room/assets/room-voice.lua")+"\n"+(FIXTURE/"puppet.lua").read_text(encoding="utf-8"))
    (assets/"faces.lua").write_text(script,encoding="utf-8")
    return project,script


def record(package, folder, interactions):
    folder.mkdir()
    steps=[wait(8),shot("idle")]
    for i, busy_click in enumerate(interactions):
        steps.extend([click("room-voice-talk"),wait(30),shot("speaking-"+str(i))])
        if busy_click:
            steps.append(click("room-voice-talk"))
        steps.extend([wait(220),shot("released-"+str(i))])
    save(folder/"steps.json",dict(schemaVersion=1,steps=steps))
    save(folder/"input.json",dict(schemaVersion=1,actions=[]))
    cmd=[package/"bin/AzurePlayer.exe","--project",package/"game/project.azureproject","--resource-root",folder,
         "--save-root",folder/"profile","--game-actions",folder/"input.json","--fixed-frame-step","--capture-fps","60",
         "--validation-script",folder/"steps.json","--validation-report",folder/"validation.json",
         "--runtime-report",folder/"runtime.json","--smoke-frames",str(len(interactions)*270+20),
         "--width","640","--height","360"]
    with (folder/"player.log").open("wb") as log:
        subprocess.run(cmd,cwd=folder,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=180)
    assert read(folder/"validation.json")["passed"]
    report=read(folder/"runtime.json")
    assert not report["scriptErrors"] and not report["presentationErrors"] and report["uiDrawCalls"]>0
    assert report["audioStarts"]==len(interactions),report["audioStarts"]
    log=(folder/"player.log").read_text(encoding="utf-8")
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    path,=(folder/"profile").glob("project-*/save-puppet-events.json")
    version,events=read(path)["payload"]
    assert version==1 and len(events)==len(interactions)
    frames={}
    for frame in report["routeFrames"]:
        assert not frame["presentationErrors"] and not frame["scriptErrors"]
        track,=[anim for anim in frame["animations"] if anim["node"]=="puppet"]
        frames[frame["frame"]]=(*track["morph"],frame["audioStarts"])
    return events,frames,log


def verify(package, folder, bindings, interactions):
    events,frames,log=record(package,folder,interactions)
    observations=[]
    for i,(row,tick,start,stop,release,asset,position) in enumerate(events):
        file,brow,peak=bindings[row]
        assert asset=="assets:/"+file and start==tick and start<stop<release
        assert abs(release-stop-60)<=2,(release,stop)
        path=package/"game/assets"/file
        assert digest(path)==digest(FIXTURE/file), (row,file)
        with wave.open(str(path),"rb") as wav:
            length=wav.getnframes()/wav.getframerate()
        assert abs(length-position)<.04 and str(path) in log,(file,length,position)
        onset=next(f for f,v in frames.items() if v[2]==i+1)
        offset=onset-start
        frame=lambda t:frames[int(t+offset)]
        assert frame(start)[1]==0 and frame(start-1)[1]==0
        first=next(f for f in range(onset,onset+15) if frames[f][1]>.0001)
        assert 0<first-onset<=3
        assert abs(frame(start+30)[0]-brow)<1e-5,(row,brow,frame(start+30))
        maximum=max(frame(t)[1] for t in range(int(start+10),int(stop)))
        assert abs(maximum-peak)<.04,(row,maximum,peak)
        assert frame(stop+16)[1]<.0001 and abs(frame(stop+18)[0]-brow)<1e-5
        assert max(frame(release+18)[:2])<.0001
        with Image.open(folder/"captures/idle.png") as a,Image.open(folder/f"captures/speaking-{i}.png") as b:
            crop=(190,20,620,340)
            difference=ImageChops.difference(a.convert("RGB").crop(crop),b.convert("RGB").crop(crop))
            assert difference.getbbox(),(row,"No rendered pose change")
        observations.append(dict(row=row,voice=file,voiceSha256=digest(path),selected=tick,audioFrame=onset,
            firstOpen=first,stopFrame=int(stop+offset),closedBy=int(stop+offset+16),neutralBy=int(release+offset+18),
            brow=frame(start+30)[0],peak=maximum,duration=length,
            openingWeights=[frame(start+j)[1] for j in (0,1,3,6,12)],
            closingWeights=[frame(stop+j)[1] for j in (0,3,6,12,16)]))
    return observations


def run(install,root):
    root.mkdir(parents=True,exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"]=str(root)
    project,script=prepare_project(root,CATALOG)
    editor=install/"bin/AzureRender.exe"
    base,edit="assets:/faces.lua","assets:/retake.lua"
    changed=script.replace('label="Paper",expression=1','label="Paper",expression=7')
    assert changed!=script
    (project.parent/"assets/retake.lua").write_text(changed,encoding="utf-8")
    with EditorHost(editor,project,root/"author") as host:
        host.edit("script.attach",node="observer",asset=base)
        host.click("save")
    packages={}
    with EditorHost(editor,project,root/"reopen") as host:
        packages["original"]=publish(host,install,root/"original")
        host.edit("node.select",id="paper")
        host.edit("component.field",type="azure.audio-source",field="asset",value="assets:/retake.wav")
        host.edit("node.select",id="observer")
        host.edit("component.field",type="azure.script",field="asset",value=edit)
        host.click("save")
        packages["changed"]=publish(host,install,root/"changed")
        host.edit("history.undo")
        host.click("save")
        packages["undo-face"]=publish(host,install,root/"undo-face")
        host.edit("history.undo")
        host.click("save")
    with EditorHost(editor,project,root/"undo-reopen") as host:
        packages["undo"]=publish(host,install,root/"undo")
    cases={}
    for tag,package in packages.items():
        replacing=tag in ("changed","undo-face")
        expected={"paper":("retake.wav" if replacing else "paper.wav",.95 if tag=="changed" else .24,.8),
                  "ink":("ink.wav",.72,.44)}
        cases[tag]=verify(package,root/("play-"+tag),expected,[False,False])
        assert {r["row"] for r in cases[tag]}==set(expected)
    scene=lambda tag:packages[tag]/"game/assets/menu.azurelevel"
    assert digest(scene("original"))==digest(scene("undo"))!=digest(scene("changed"))
    save(root/"summary.json",dict(revision=REV,rows=CATALOG,cases=cases,facesSha256=digest(project.parent/"assets/owl.gltf"),
         manifests={k:digest(p/"game_manifest.json") for k,p in packages.items()},reader="room-voice.lua",fps=60,
         editorSha256=digest(editor),playerSha256=digest(install/"bin/AzurePlayer.exe")))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("install","output"):
        parser.add_argument("--"+name,type=Path,required=True)
    a=parser.parse_args()
    run(a.install.resolve(),a.output.resolve())
