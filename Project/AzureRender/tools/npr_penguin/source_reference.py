"""Sample the recovered controller and Avatar with the inputs recorded by the room Player."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import zipfile


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def schedule(trace, commands):
    gaze = start = wanted = age = 0.
    duration = 0.
    previous = None
    body = face = 0
    frames = []
    for tick,row,voice,active,*fields in trace:
        dt = fields[-1]
        if (row,active) != previous:
            command = commands[row]
            if active:
                if int(command["BodyMotion"]) >= 0:
                    body = int(command["BodyMotion"])
                if int(command["FacialMotion"]) >= 0:
                    face = int(command["FacialMotion"])
                start, wanted, duration, age = gaze,float(command["LookScale"]),float(command["LookSpeedSeconds"]),0.
                assert command["LookEaseType"] == "0"
            else:
                body=face=0
                gaze=start=wanted=duration=0.
            previous = row,active
        age += dt
        fraction = min(1.,age/duration) if duration else 1.
        gaze = wanted + (start-wanted)*(1-fraction)**2
        frames.append(dict(row=row if active else 0,dt=dt,body=body,face=face,speaking=bool(voice),gaze=gaze))
    return dict(frames=frames,elapsedBefore=max(0.,trace[0][-2]-trace[0][-1]))


def run(unity, room, source, catalog, trace, output, calibration_only=False):
    output.mkdir()
    project=output/"Unity"
    lock=read(room/"smalltalk-penguin-receipt.json")
    graph=read(catalog/"source-lock/animation-graph.json")
    archive=catalog/"story-motion-reference/opening-face/plank-layer/TutorialUnityProbe-rebuild.zip"
    with zipfile.ZipFile(archive) as z:
        for entry in z.namelist():
            if entry.startswith(("Assets/","Packages/","ProjectSettings/")) or entry in ("story-body-probe.json","story-face-probe.json"):
                if not (project/entry).resolve().is_relative_to(project.resolve()):
                    raise ValueError(entry)
                z.extract(entry,project)
    assert digest(project/graph["source"])==graph["sourceSHA256"]==digest(source/graph["source"])
    assert digest(project/"Assets/CharacterAvatar.asset")==lock["sourcePose"]["avatarSHA256"]
    for name in ("anim_lookplayer_start","anim_story_base001_base"):
        relative=Path("Assets/AnimationClip")/(name+".anim")
        assert digest(project/relative)==digest(source/relative)
    shutil.copyfile(Path(__file__).with_name("PenguinLayerProbe.cs"),project/"Assets/Editor/PenguinLayerProbe.cs")
    method="Calibrate"
    expected=["penguin-gaze-hips.json"]
    if not calibration_only:
        if not trace:
            raise ValueError("Full controller comparison requires the room's Player trace")
        data=read(room/"penguin-layer-receipt.json")
        assert data["graph"]==graph["sourceSHA256"] and data["avatar"]==lock["sourcePose"]["avatarSHA256"]
        originals=dict(data["chapter"]["origins"]["assets"])
        originals.update({r["source"]:r["sha256"] for r in data["body"].values()})
        for relative,checksum in originals.items():
            if relative.endswith(".anim"):
                assert digest(source/relative)==checksum
                for suffix in ("",".meta"):
                    shutil.copyfile(str(source/relative)+suffix,str(project/relative)+suffix)
        face=read(project/"story-face-probe.json")
        face["bodyClips"]=[r["source"] for r in data["body"].values()]
        (project/"story-face-probe.json").write_text(json.dumps(face),encoding="utf-8")
        with gzip.open(trace,"rt",encoding="utf-8") as f:
            rows=json.load(f)
        inventory=read(catalog/"source-lock/story-inventory.json")
        (project/"penguin-schedule.json").write_text(json.dumps(schedule(rows,inventory["commands"]),separators=(",",":")),encoding="utf-8")
        method="Run"
        expected.extend(("penguin-source.json.gz","story-body-face-clips.json.gz"))
    subprocess.run([unity,"-batchmode","-nographics","-quit","-projectPath",project,
        "-executeMethod","PenguinLayerProbe."+method,"-logFile",output/"unity.log"],check=True,timeout=600)
    for name in expected:
        if not (project/name).is_file():
            raise ValueError(f"Missing source capture {name}")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for k in ("unity","room","source","catalog","output"):
        p.add_argument("--"+k,type=Path,required=True)
    p.add_argument("--trace",type=Path)
    p.add_argument("--calibration-only",action="store_true")
    run(**{k:v.resolve() if isinstance(v,Path) else v for k,v in vars(p.parse_args()).items()})
