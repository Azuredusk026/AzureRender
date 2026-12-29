"""Author and buy a desk decoration, checking the shop UI, saved ledger and 3D scene."""
import engine_paths
import argparse
import base64
import json
import math
import os
from pathlib import Path
import struct
import subprocess

from PIL import Image, ImageChops
from editor_test_host import EditorHost
from test_editor_reply_locales import click, component, write_tone
from test_editor_story_choice import digest, prepare, read, save

PAID, BASIC = "Cup_2A", "MugCup_1"
FIXTURE = engine_paths.ROOT / "tests/fixtures/decoration_shop"
LABELS = ["Points: 2999", "Points: 3000", "Points: 0", BASIC, PAID, "Choose a cup",
          "Not enough points", "Price: 3000", "Purchased and selected", "Cup selected", "Confirm", "Unavailable", ""]


def mug(path, rgb, radius, height):
    positions, normals = [], []
    def face(a, b, c):
        u, v = ([q-p for p, q in zip(a, other)] for other in (b, c))
        n = (u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0])
        length = math.sqrt(sum(i*i for i in n))
        positions.extend((a,b,c))
        normals.extend([tuple(i/length for i in n)]*3)
    def ring(r, y, angle):
        return (r*math.cos(angle), y, r*math.sin(angle))
    profile = [(radius*.8,0), (radius,height), (radius-.05,height), (radius*.8-.05,.08)]
    for i in range(28):
        a, b = [math.tau*j/28 for j in (i,i+1)]
        for (r,y), (s,z) in zip(profile, profile[1:]):
            p,q,u,v = ring(r,y,a),ring(r,y,b),ring(s,z,a),ring(s,z,b)
            face(p,u,q)
            face(q,u,v)
        face((0,.08,0),ring(profile[-1][0],.08,b),ring(profile[-1][0],.08,a))
    def handle(i,j):
        a,b = math.tau*i/20,math.tau*j/8
        return (radius + .19*math.cos(a) + .035*math.cos(a)*math.cos(b),
                height*.52 + .22*math.sin(a) + .035*math.sin(a)*math.cos(b), .035*math.sin(b))
    for i in range(20):
        for j in range(8):
            a,b,c,d = handle(i,j),handle(i+1,j),handle(i,j+1),handle(i+1,j+1)
            face(a,b,c)
            face(c,b,d)
    count = len(positions)
    size = count * 12
    blob = b"".join(struct.pack("<3f", *p) for p in positions+normals)
    save(path, dict(asset={"version":"2.0"}, scene=0, scenes=[{"nodes":[0]}], nodes=[{"mesh":0}],
         buffers=[dict(byteLength=len(blob),uri="data:application/octet-stream;base64,"+base64.b64encode(blob).decode())],
         bufferViews=[dict(buffer=0,byteOffset=i*size,byteLength=size) for i in range(2)],
         accessors=[dict(bufferView=0,componentType=5126,count=count,type="VEC3",
                         min=list(map(min,zip(*positions))),max=list(map(max,zip(*positions)))),
                    dict(bufferView=1,componentType=5126,count=count,type="VEC3")],
         meshes=[dict(primitives=[dict(attributes={"POSITION":0,"NORMAL":1},material=0)])],
         materials=[dict(doubleSided=True,pbrMetallicRoughness=dict(baseColorFactor=[*rgb,1],metallicFactor=0,
                         roughnessFactor=.8))]))


def hud(assets, labels, extra=""):
    buttons = '<button id="desk" data-action="desk" style="top:4px">Desk</button><div id="shop">'
    for i,(action,label) in enumerate([("paid","Buy / select cup"),("basic","Default cup")]):
        buttons += f'<button id="{action}" data-action="{action}" style="top:{30+i*26}px">{label}</button>'
    buttons += ('<div class="line" style="top:82px"></div><button id="confirm" data-action="confirm" '
                'style="top:82px">Confirm</button><div class="line" id="unavailable" style="top:82px">Unavailable</div>'
                + extra + '</div>')
    references = "".join(f'<div class="ref" style="top:{4+i*23}px">{text}</div>' for i,text in enumerate(labels))
    (assets/"menu.rml").write_text('<rml><head><style>body { font-family:LatoLatin; margin:0px; } '
        '.line, .ref, button {position:absolute; left:4px; width:176px; height:22px; padding:0px; margin:0px; '
        'border-width:0px; text-align:left; font-size:15px; background-color:#253040; color:white;} '
        '.ref {left:460px;}</style></head><body>'+buttons+
        '<div class="line" id="balance" style="top:121px"></div><div class="line" id="active" style="top:146px"></div>'
        '<div class="line" id="status" style="top:171px"></div>'+references+'</body></rml>', encoding="utf-8")


def fixture(root, wallet):
    project = prepare(root)
    assets = project.parent / "assets"
    config = read(project)
    config["runtime"]["input"].update({action:[] for action in ("desk","paid","basic","confirm")})
    save(project, config)
    hud(assets,LABELS)
    (assets/"shop.lua").write_text(wallet.read_text(encoding="utf-8")+"\n"+(FIXTURE/"shop.lua").read_text(encoding="utf-8"),encoding="utf-8")
    level = read(assets/"menu.azurelevel")
    level["nodes"] = level["nodes"][:1]
    write_tone(assets/"buy.wav",784)
    level["nodes"][0]["components"]["azure.audio-source"]=component("azure.audio-source",asset="assets:/buy.wav",autoplay=False,loop=False)
    level["resources"] = []
    for name, rgb, radius, height in ((BASIC,(.75,.27,.12),.28,.65),(PAID,(.08,.65,.65),.42,.42)):
        mug(assets/(name+".gltf"),rgb,radius,height)
        level["resources"].append(dict(id=name,asset="assets:/"+name+".gltf"))
        level["nodes"].append(dict(id=name,resourceId=name,components={
            "azure.transform":component("azure.transform", translation=[0,.72,-1] if name==BASIC else [1,.72,-1]),
            "azure.renderable":component("azure.renderable",visible=name==BASIC)}))
    save(assets/"menu.azurelevel",level)
    return project


def slot_folder(profile,project):
    return profile/("project-"+read(project)["id"].encode().hex())


def funded(profile,project,points):
    slot = slot_folder(profile,project)
    slot.mkdir(parents=True)
    save(slot/"save-work-calendar.json",dict(schemaVersion=1,payload=[2,[],[12,0,points],0]))


def play(player,project,profile,folder,steps,labels=LABELS,expected_chimes=0):
    folder.mkdir()
    wait = dict(op="wait-frames", frames=5)
    script = [wait]
    for i,(button,checks) in enumerate(steps):
        if button:
            script.extend([click(button),wait])
        script.extend([dict(op="screenshot",label=f"shop-{i}"),wait])
    save(folder/"steps.json",dict(schemaVersion=1,steps=script))
    cmd=[player,"--project",project,"--resource-root",folder,"--save-root",profile,"--fixed-frame-step",
         "--width","640","--height","384","--smoke-frames",str(45+24*len(steps)),
         "--validation-script",folder/"steps.json","--validation-report",folder/"validation.json",
         "--runtime-report",folder/"runtime.json"]
    with (folder/"player.log").open("wb") as log:
        subprocess.run(cmd,cwd=folder,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120)
    assert read(folder/"validation.json")["passed"]
    runtime=read(folder/"runtime.json")
    assert not runtime["presentationErrors"] and not runtime["scriptErrors"] and runtime["uiDrawCalls"]>0
    assert runtime["audioStarts"]==expected_chimes,runtime["audioStarts"]
    log=(folder/"player.log").read_text(encoding="utf-8")
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    for i,(_,checks) in enumerate(steps):
        with Image.open(folder/"captures"/f"shop-{i}.png") as image:
            image=image.convert("RGB")
            for top,label in checks.items():
                y=4+23*labels.index(label)
                actual=image.crop((5,top,179,top+21))
                ref=image.crop((461,y,635,y+21))
                assert ImageChops.difference(actual,ref).getbbox() is None,(folder,i,top,label)
                assert not label or len(actual.getcolors(174*21))>1
    return {n["id"]:n["visible"] for n in runtime["nodes"] if n["id"] not in ("observer",)}


def view(folder,index):
    with Image.open(folder/"captures"/f"shop-{index}.png") as image:
        return image.convert("RGB").crop((182,30,456,361))


def run(editor,player,wallet,root):
    root.mkdir(parents=True,exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"]=str(root)
    project=fixture(root,wallet)
    with EditorHost(editor,project,root/"author") as host:
        host.edit("script.attach",node="observer",asset="assets:/shop.lua")
        host.edit("node.select",id=PAID)
        host.edit("component.field",type="azure.transform",field="translation",value=[0,.72,-1])
        host.click("save")
        assert not host.workspace()["dirty"]
    scene=project.parent/"assets/menu.azurelevel"
    saved=digest(scene)
    with EditorHost(editor,project,root/"reopen") as host:
        host.edit("node.select",id=PAID)
        assert not host.workspace()["dirty"]
    assert digest(scene)==saved
    poor, exact=root/"short-profile",root/"exact-profile"
    funded(poor,project,2999)
    funded(exact,project,3000)
    short=play(player,project,poor,root/"short",[("desk",{121:"Points: 2999",146:BASIC}),
               ("paid",{82:"Unavailable",121:"Points: 2999",146:BASIC,171:"Not enough points"})])
    assert short=={BASIC:True,PAID:False},short
    assert not (slot_folder(poor,project)/"save-room-purchases.json").exists()
    buy=play(player,project,exact,root/"buy",[("desk",{121:"Points: 3000",146:BASIC}),
             ("paid",{82:"Confirm",121:"Points: 3000",146:BASIC,171:"Price: 3000"}),
             ("confirm",{121:"Points: 0",146:PAID,171:"Purchased and selected"})],expected_chimes=1)
    assert buy=={BASIC:False,PAID:True},buy
    slot=slot_folder(exact,project)
    ledger=slot/"save-room-purchases.json"
    evidence=ledger.read_bytes()
    assert json.loads(evidence)["payload"]==[1,[[PAID,3000]]]
    assert read(slot/"save-desk-cup.json")["payload"]==[1,PAID]
    restored=play(player,project,exact,root/"restored",[(None,{121:"Points: 0",146:PAID}),
                  ("desk",{121:"Points: 0",146:PAID}),("paid",{121:"Points: 0",146:PAID,171:"Cup selected"}),
                  ("paid",{121:"Points: 0",146:PAID,171:"Cup selected"})])
    assert restored==buy and ledger.read_bytes()==evidence
    base,obtained=view(root/"buy",1),view(root/"buy",2)
    assert ImageChops.difference(base,view(root/"short",1)).getbbox() is None
    assert ImageChops.difference(obtained,view(root/"restored",3)).getbbox() is None
    changed=sum(a!=b for a,b in zip(base.tobytes()[::3],obtained.tobytes()[::3]))
    assert changed>200,changed
    save(root/"summary.json",dict(item=PAID,price=3000,short=short,purchased=buy,reopened=restored,
         pointBalances=[2999,0,0],ledger=json.loads(evidence),ledgerSha256=digest(ledger),selected=read(slot/"save-desk-cup.json"),
         changedRedPixels=changed,sceneSha256=saved,walletSha256=digest(wallet),editorSha256=digest(editor),playerSha256=digest(player)))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("editor","player","wallet","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    args=parser.parse_args()
    run(args.editor.resolve(),args.player.resolve(),args.wallet.resolve(),args.output.resolve())
