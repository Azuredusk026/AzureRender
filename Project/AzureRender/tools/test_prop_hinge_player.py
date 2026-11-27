"""Replay a self-authored rigid prop in the public scene inspection project."""
import argparse
import base64
from copy import deepcopy
import math
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

import numpy as np
from PIL import Image

from test_editor_story_choice import digest, read, save


ENGINE = Path(__file__).resolve().parents[1]
TEMPLATE = ENGINE / "assets_public/scene_inspector"
AXIS = (0, 0, 1)
KEYS = (0, .36, .72)
ANGLES = (-12, 96, 68)
ORIGIN = (.15, -.16, -.65)
HINGE = (0, -.12, 0)
ARM = (.39, 0, 0)
TIP = (.82, 0, .04)
BASE = (0, -.46, 0)
TRIGGERS = (8, 45)
FPS = 30
FRAMES = 77


def component(kind, **values):
    return {"type": kind, "version": 1, "data": values}


def quaternion(degrees):
    angle = math.radians(degrees) * .5
    return [*(math.sin(angle)*value for value in AXIS), math.cos(angle)]


def make_asset(cube, output):
    model = read(cube)
    buffer = bytearray()

    def accessor(values, kind):
        offset = len(buffer)
        for row in values:
            buffer.extend(struct.pack("<" + "f"*len(row), *row))
        view = len(model["bufferViews"])
        model["bufferViews"].append(dict(buffer=len(model["buffers"]), byteOffset=offset, byteLength=len(buffer)-offset))
        index = len(model["accessors"])
        model["accessors"].append(dict(bufferView=view, componentType=5126, count=len(values), type=kind,
            min=list(map(min, zip(*values))), max=list(map(max, zip(*values)))))
        return index

    mesh = model["meshes"][0]
    model["materials"] = []
    model["meshes"] = []
    for name, color in (("base", [.24,.31,.39,1]), ("arm", [.81,.46,.12,1]), ("tip", [.94,.15,.07,1])):
        part = deepcopy(mesh)
        part["name"] = name
        for primitive in part["primitives"]:
            primitive["material"] = len(model["materials"])
        model["materials"].append(dict(name=name, pbrMetallicRoughness=dict(
            baseColorFactor=color, metallicFactor=0., roughnessFactor=.65)))
        model["meshes"].append(part)
    model["name"] = "Archive signal arm"
    model["nodes"] = [
        dict(name="mount", translation=ORIGIN, children=[1,2]),
        dict(name="base", translation=BASE, scale=(1.1,.18,.34), mesh=0),
        dict(name="hinge", translation=HINGE, rotation=quaternion(ANGLES[0]), children=[3,4]),
        dict(name="arm", translation=ARM, scale=(.78,.13,.18), mesh=1),
        dict(name="tip", translation=TIP, scale=(.20,.28,.22), mesh=2),
    ]
    model["scenes"] = [dict(nodes=[0])]
    model["animations"] = []
    for name, angles in (("folded", (ANGLES[0],)*len(KEYS)), ("signal-stroke", ANGLES)):
        time_input = accessor([(t,) for t in KEYS], "SCALAR")
        rotation = accessor([quaternion(a) for a in angles], "VEC4")
        model["animations"].append(dict(name=name,
            samplers=[dict(input=time_input,output=rotation,interpolation="LINEAR")],
            channels=[dict(sampler=0,target=dict(node=2,path="rotation"))]))
    model["buffers"].append(dict(byteLength=len(buffer),
        uri="data:application/octet-stream;base64,"+base64.b64encode(buffer).decode("ascii")))
    save(output, model)


def prepare(directory):
    shutil.copytree(TEMPLATE, directory, ignore=shutil.ignore_patterns(".azure"))
    assets = directory / "assets"
    project = directory / "project.azureproject"
    data = read(project)
    data.update(name="Archive Signal Arm", startupScene="assets:/arm.azurelevel")
    data["runtime"]["input"] = {"signal-stroke": [70]}
    data["runtime"]["systems"] = [system for system in data["runtime"]["systems"] if system["id"] != "interaction"]
    save(project,data)
    make_asset(assets/"cube.gltf",assets/"arm.gltf")
    states = [dict(name=name,clip=clip,loop=False) for name,clip in (("ready",0),("stroke-a",1),("stroke-b",1))]
    save(assets/"arm.json",dict(schemaVersion=1, initial="ready", states=states, transitions=[]))
    scene = read(assets/"inspection.azurelevel")
    scene.update(id="archive-signal-arm", resources=[dict(id="prop",asset="assets:/arm.gltf")])
    scene["nodes"] = [dict(id="prop",resourceId="prop",components={
        "azure.transform": component("azure.transform"),
        "azure.animator": component("azure.animator",asset="assets:/arm.json",state="ready"),
        "azure.script": component("azure.script",asset="assets:/arm.lua"),
    })]
    save(assets/"arm.azurelevel",scene)
    (assets/"arm.lua").write_text(
        'local nextStroke = "stroke-a"\n'
        'function update()\n'
        '    if self:pressed("signal-stroke") then\n'
        '        self:set("azure.animator", "state", nextStroke)\n'
        '        nextStroke = nextStroke == "stroke-a" and "stroke-b" or "stroke-a"\n'
        '    end\n'
        'end\n',encoding="utf-8")
    return project


def expected_world(clip, time):
    if clip == 0 or time <= KEYS[0]:
        z,w = quaternion(ANGLES[0])[2:]
    elif time >= KEYS[-1]:
        z,w = quaternion(ANGLES[-1])[2:]
    else:
        right = 1 if time <= KEYS[1] else 2
        a,b = KEYS[right-1:right+1]
        scale = (time-a)/(b-a)
        # Spherical rotation interpolation on one fixed axis is linear in angle.
        angle = ANGLES[right-1] + scale*(ANGLES[right]-ANGLES[right-1])
        z,w = quaternion(angle)[2:]
    c,s = 1-2*z*z,2*z*w

    def transform(position, size=(1,1,1)):
        matrix = np.diag((*size,1.))
        matrix[:3,3] = position
        return matrix

    mount = transform(ORIGIN)
    hinge = mount @ transform(HINGE)
    hinge[:2,:2] = ((c,-s),(s,c))
    return [mount,mount@transform(BASE,(1.1,.18,.34)),hinge,hinge@transform(ARM,(.78,.13,.18)),
            hinge@transform(TIP,(.20,.28,.22))]


def check_matrices(probe, model, samples, directory, prefix):
    request, matrices = (directory/(prefix+name) for name in ("-pose-input.json","-world-matrices.json"))
    save(request,samples)
    subprocess.run([probe,"--sample",model,request,matrices],check=True,timeout=45)
    readback = np.asarray(read(matrices),dtype=float).reshape(len(samples),5,4,4).transpose(0,1,3,2)
    expected = np.array([expected_world(s["clip"],s["time"]) for s in samples])
    error = float(np.max(np.abs(readback-expected)))
    assert error < 1e-5, error
    return error, readback[:,4,:3,3]


def frames(player, project, directory):
    events = [dict(frame=f+offset,action="key",key=70,down=not offset)
              for f in TRIGGERS for offset in (0,1)]
    actions = directory/"input.json"
    save(actions,dict(schemaVersion=1,actions=events))
    report = directory/"runtime.json"
    captures = directory/"frames"
    command = [player,"--project",project,"--game-actions",actions,"--runtime-report",report,
        "--width","640","--height","360","--capture-dir",captures,"--capture-fps",str(FPS),
        "--capture-frames",str(FRAMES),"--qa-camera","full-body-front",
        "--qa-light","stylized-key","--qa-animation"]
    with (directory/"player.log").open("wb") as log:
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        subprocess.run(command,cwd=directory,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=180,startupinfo=startup)


def verify_capture(probe, model, directory):
    runtime = read(directory/"runtime.json")
    log = (directory/"player.log").read_text(encoding="utf-8",errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log and not any(s in log for s in ("Validation Error","VUID-"))
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"], runtime
    assert runtime["replayedActions"]==2*len(TRIGGERS)
    observations = runtime["routeFrames"]
    pictures = sorted((directory/"frames").glob("frame_*.png"))
    assert len(observations)==len(pictures)==FRAMES
    clocks = [next(a for a in row["animations"] if a["node"]=="prop") for row in observations]
    starts = [i for i,(a,b) in enumerate(zip(clocks,clocks[1:]),1)
              if b["clip"]==1 and (a["clip"]==0 or b["time"]<a["time"])]
    assert len(starts)==2, starts
    assert all(abs(observations[i]["frame"]-f)<=2 for i,f in zip(starts,TRIGGERS,strict=True))
    timed_samples = [dict(clip=a["clip"],time=a["time"],loop=False) for a in clocks]
    error, points = check_matrices(probe,model,timed_samples,directory,"player-clock")
    first,second = starts
    middle = next(i for i in range(first,second) if clocks[i]["time"]>=.32)
    end = next(i for i in range(first,second) if clocks[i]["time"]>=.76)
    final = next(i for i in range(second,len(clocks)) if clocks[i]["time"]>=.76)
    assert np.max(np.abs(points[end:second]-points[end]))<1e-6
    assert np.max(np.abs(points[final:]-points[end]))<1e-6
    assert clocks[first]["time"]<=1/FPS+1e-6 and clocks[second]["time"]<=1/FPS+1e-6
    assert np.max(np.abs(points[first]-points[second]))<.011
    labels = dict(before=first-1,moving=middle,held=end,retriggered=second,heldAgain=final)
    changed = [pixel_difference(pictures[a],pictures[b]) for a,b in
               ((first-1,middle),(middle,end),(end,second),(second,final))]
    assert min(changed)>100, changed
    held_difference = [pixel_difference(pictures[a],pictures[b]) for a,b in
                       ((end,second-1),(end,final),(final,len(pictures)-1))]
    assert max(held_difference)<max(60,min(changed)//8), (held_difference,changed)
    for name,index in labels.items():
        shutil.copyfile(pictures[index],directory/(name+".png"))
    return dict(frames=len(observations),maxWorldError=error,
                observedFrames={name:observations[i]["frame"] for name,i in labels.items()},
                phaseClocks={name:clocks[i]["time"] for name,i in labels.items()},
                phaseTipWorld={name:points[i].tolist() for name,i in labels.items()},
                changedPixels=changed,heldDifferencePixels=held_difference)


def pixel_difference(first, second):
    with Image.open(first) as a,Image.open(second) as b:
        # Exclude the footer and compare only changes larger than a color quantization step.
        image = np.asarray(a.convert("RGB"),dtype=np.int16)[:300] - np.asarray(b.convert("RGB"),dtype=np.int16)[:300]
    return int(np.count_nonzero(np.max(np.abs(image),axis=2)>8))


def run(probe, output, player=None):
    output.mkdir()
    project = prepare(output/"project")
    model = project.parent/"assets/arm.gltf"
    samples=[dict(clip=clip,time=time,loop=False) for clip,time in
             [(0,0),*((1,t) for t in (0,.18,.36,.54,.72,1.4,0,.18,.72,.06,.28,.58))]]
    error, tip = check_matrices(probe,model,samples,output,"offline")
    assert np.max(np.abs(tip[5]-tip[6]))<1e-6
    assert np.max(np.abs(tip[1]-tip[7]))<1e-6
    report = dict(assetSHA256=digest(model), graphSHA256=digest(model.with_name("arm.json")),
                  modelSamples=len(samples),offlineMaxWorldError=error)
    if player:
        frames(player,project,output)
        report.update(playerSHA256=digest(player),**verify_capture(probe,model,output))
    save(output/"summary.json",report)
    print(report)


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe",type=Path,required=True)
    parser.add_argument("--output",type=Path)
    parser.add_argument("--player",type=Path)
    options = parser.parse_args()
    player = options.player.resolve() if options.player else None
    if options.output:
        run(options.probe.resolve(),options.output.resolve(),player)
    else:
        with tempfile.TemporaryDirectory(prefix="azure-prop-") as temp:
            run(options.probe.resolve(),Path(temp)/"replay",player)
