"""Replay third-person camera input in the original courtyard and an L-shaped passage."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import hashlib
from pathlib import Path
import subprocess

from character_test_fixture import copy_courtyard_fixture
from test_third_person_grounding import read, write

KEYS = {"W": 87, "S": 83, "D": 68, "shift": 340}
ROUTES = {
    "courtyard": (360, [
        (14,"W",True),(29,"shift",True),(52,"shift",False),(172,"W",False),
        (183,"orbit",1000),(204,"orbit",-1000),(242,"S",True),(297,"S",False),
        (306,"orbit",400),(315,"wheel",1),(330,"orbit",-400),(334,"wheel",-1),
    ]),
    "passage": (615, [
        (14,"W",True),(32,"shift",True),(48,"shift",False),(68,"W",False),
        (77,"orbit",500),(91,"orbit",500),(105,"orbit",-1000),
        (121,"W",True),(143,"shift",True),(152,"shift",False),(190,"W",False),
        (204,"D",True),(270,"D",False),
        (278,"orbit",250),(288,"orbit",-500),(300,"orbit",250),
        (310,"D",True),(399,"D",False),
        (414,"W",True),(444,"shift",True),(455,"shift",False),(529,"W",False),
        (538,"orbit",1000),(558,"orbit",-1000),
        (562,"wheel",1),(579,"wheel",-1),
    ]),
}


def box(name, center, half):
    return {"id": name, "resourceId": "cube", "components": {
        "azure.transform": {"type":"azure.transform","version":1,
                            "data":{"translation":center,"rotation":[0,0,0],"scale":half}},
        "azure.rigid-body": {"type":"azure.rigid-body","version":1,"data":{"halfExtent":[1,1,1]}},
    }}


def prepare(root, scene):
    root.mkdir(parents=True)
    game = root/"game"
    copy_courtyard_fixture(game)
    level_path = game/"assets/courtyard.azurelevel"
    level = read(level_path)
    nodes = {node["id"]:node for node in level["nodes"]}
    camera = nodes["camera"]["components"]["azure.third-person-camera"]["data"]
    camera.update(distance=3.4, shoulder=.22, targetHeight=1.0, collisionRadius=.12, sensitivity=.18)
    if scene=="passage":
        level["id"] = "original-camera-passage"
        kept = ["hero","guide","camera","ground"]
        guide = nodes["guide"]["components"]["azure.transform"]["data"]
        guide["translation"] = [2.0,0,-3.5]
        level["nodes"] = [nodes[name] for name in kept]+[
            box("entry-left",[-1.06,1.32,-2.15],[.12,1.32,3.17]),
            box("entry-right",[1.06,1.32,-1.56],[.12,1.32,2.32]),
            box("door-left",[-.78,1.05,-2.22],[.23,1.05,.12]),
            box("door-right",[.78,1.05,-2.22],[.23,1.05,.12]),
            box("door-head",[0,2.25,-2.22],[1.07,.15,.12]),
            box("turn-south",[1.15,1.32,-5.23],[2.35,1.32,.13]),
            box("turn-north",[2.38,1.32,-3.58],[1.42,1.32,.13]),
            box("column",[2.07,1.24,-3.98],[.22,1.24,.23]),
            box("inner-elbow",[3.66,1.32,-7.26],[.14,1.32,2.16]),
            box("outer-elbow",[5.50,1.32,-6.17],[.13,1.32,3.25]),
            box("outer-north",[4.57,1.32,-3.58],[.93,1.32,.13]),
            box("end-wall",[4.62,1.32,-9.34],[.91,1.32,.13]),
        ]
    write(level_path,level)
    events = []
    for frame,control,value in ROUTES[scene][1]:
        if control in KEYS:
            events.append({"frame":frame,"action":"key","key":KEYS[control],"down":value})
        else:
            events.append({"frame":frame,"action":"camera","x":value if control=="orbit" else 0,
                           "y":0,"scroll":value if control=="wheel" else 0})
    write(root/"input.json",{"schemaVersion":1,"actions":events})


def record(player, root, scene, capture):
    prepare(root,scene)
    count, events = ROUTES[scene]
    command = [str(player),"--project",str(root/"game/project.azureproject"),"--width","960","--height","540",
               "--fixed-frame-step","--capture-fps","60","--runtime-report",str(root/"runtime.json"),
               "--game-actions",str(root/"input.json")]
    if capture:
        command += ["--capture-frames",str(count),"--capture-dir",str(root/"frames")]
    else:
        command += ["--smoke-frames",str(count)]
    write(root/"command.json",command)
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    with (root/"player.log").open("wb") as log:
        subprocess.run(command,cwd=root,stdout=log,stderr=log,startupinfo=startup,timeout=600,check=True)
    result = read(root/"runtime.json")
    assert len(result["routeFrames"])==count and result["replayedActions"]==len(events)
    assert not (result["replayDelayedFrames"] or result["presentationErrors"] or result["scriptErrors"])
    log = (root/"player.log").read_text(encoding="utf-8",errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log
    assert all(error not in log for error in ("VUID-","Validation Error","SYNC-HAZARD"))
    if capture:
        expected = read(root/"frames/capture_manifest.json")
        assert [expected[k] for k in ("capturedFrames","renderedFrames","fps")] == [count,count,60]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable",type=Path,required=True)
    parser.add_argument("--output",type=Path,required=True)
    parser.add_argument("--capture",action="store_true")
    args=parser.parse_args()
    root, exe = args.output.resolve(), args.executable.resolve()
    for scene in ROUTES:
        record(exe,root/scene,scene,args.capture)
    with exe.open("rb") as stream:
        checksum=hashlib.file_digest(stream,"sha256").hexdigest()
    write(root/"capture.json",{"playerSHA256":checksum,"captured":args.capture})


if __name__ == "__main__":
    main()
