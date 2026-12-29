"""Publish a silent motion row, change its wait and undo the authored row binding."""
import engine_paths
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

from PIL import Image, ImageChops
from build_game import verify_package
from editor_test_host import EditorHost
from test_editor_motion_cue import pencil_rig
from test_editor_publish_receipt import fill
from test_editor_reply_locales import click, component
from test_editor_story_choice import digest, prepare, read, save

FIXTURE = engine_paths.ROOT / "tests/fixtures/story_timing"
OPENING, SPOKEN = "Lift the pencil.", "The ink is dry."
ROWS = """local commands = {
    {command="Text", caption="Lift the pencil.", delay=0, hold=0.4},
    {command="ChangeMotion", pose="lift"},
    {command="WaitForSeconds", seconds=3},
    {command="Text", caption="The ink is dry.", voice=true, delay=0, hold=2},
    {command="EndScenario"}
}
"""


def fixture(root, reader, rows, extra_buttons=()):
    project = prepare(root)
    assets = project.parent / "assets"
    config = read(project)
    buttons = [("enter", "Start"), ("next", "Next"), *extra_buttons]
    config["runtime"]["input"].update({name: [] for name, _ in buttons})
    save(project, config)
    pencil_rig(assets / "pencil.gltf")
    shutil.copyfile(FIXTURE / "ready.wav", assets / "ready.wav")
    save(assets / "poses.json", dict(schemaVersion=1, initial="rest", transitions=[], states=[
        dict(name="rest", clip=0, loop=True), dict(name="lift", clip=1, loop=True)]))
    level = read(assets / "menu.azurelevel")
    level["resources"].append(dict(id="pencil", asset="assets:/pencil.gltf"))
    actor = level["nodes"][1]
    actor.update(id="pencil", resourceId="pencil")
    actor["components"]["azure.animator"] = component("azure.animator", asset="assets:/poses.json", state="rest", crossfade=0)
    level["nodes"][0]["components"]["azure.audio-source"] = component(
        "azure.audio-source", asset="assets:/ready.wav", loop=False, autoplay=False)
    save(assets / "menu.azurelevel", level)
    style = ('<rml><head><style>body {font-family:LatoLatin; margin:0px;} '
             'div,button {position:absolute; left:4px; width:175px; height:22px; padding:0px; margin:0px; '
             'border-width:0px; text-align:left; font-size:15px; background-color:#263747; color:white;} '
             '</style></head><body>')
    controls = ''.join(f'<button id="{name}" data-action="{name}" style="top:{4+i*24}px">{label}</button>'
                       for i, (name,label) in enumerate(buttons))
    refs = ''.join(f'<div style="left:220px; top:{100+i*24}px">{line}</div>'
                   for i,line in enumerate(["", OPENING, SPOKEN]))
    (assets / "menu.rml").write_text(style + controls + '<div id="caption" style="top:100px"></div>' +
                                     refs + '</body></rml>', encoding="utf-8")
    script = rows + reader.read_text(encoding="utf-8") + "\n" + (FIXTURE / "theatre.lua").read_text(encoding="utf-8")
    return project, script


def publish(host, install, folder):
    folder.mkdir()
    package = folder / "游戏"
    if "output.path" not in host.workspace()["widgets"]:
        host.click("build")
    fill(host, "install.path", install)
    fill(host, "output.path", package)
    host.click("project.build")
    end = time.monotonic() + 300
    while time.monotonic() < end:
        host.call("wait-frames", frames=6, timeoutMs=60000)
        receipt = host.workspace()["build"]
        if not receipt["running"] and Path(receipt["resultOutput"]) == package:
            break
    else:
        raise TimeoutError(package)
    assert receipt["passed"], receipt
    shutil.copyfile(receipt["resultLog"], folder / "publish.log")
    save(folder / "receipt.json", receipt)
    manifest = verify_package(package)
    assert manifest["project"] == "game/project.azureproject"
    assert digest(package / "bin/AzurePlayer.exe") == digest(install / "bin/AzurePlayer.exe")
    return package


def wait(frames):
    return dict(op="wait-frames", frames=frames)


def shot(label):
    return dict(op="screenshot", label=label)


def replay(package, folder, profile, steps, frames):
    folder.mkdir()
    save(folder / "steps.json", dict(schemaVersion=1, steps=steps))
    save(folder / "input.json", dict(schemaVersion=1, actions=[]))
    player = package / "bin/AzurePlayer.exe"
    project = package / "game/project.azureproject"
    command = [player, "--project", project, "--resource-root", folder, "--save-root", profile,
               "--fixed-frame-step", "--capture-fps", "60", "--width", "480", "--height", "270",
               "--smoke-frames", str(frames), "--game-actions", folder / "input.json",
               "--validation-script", folder / "steps.json", "--validation-report", folder / "validation.json",
               "--runtime-report", folder / "runtime.json"]
    with (folder / "player.log").open("wb") as log:
        subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT, timeout=150, check=True)
    validation = read(folder / "validation.json")
    assert validation["passed"] and len(validation["steps"]) == len(steps)
    runtime = read(folder / "runtime.json")
    log = (folder / "player.log").read_text(encoding="utf-8")
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    assert not runtime["presentationErrors"] and not runtime["scriptErrors"] and runtime["uiDrawCalls"] > 0
    trace = []
    for frame in runtime["routeFrames"]:
        assert not frame["loadError"] and not frame["scriptErrors"] and not frame["presentationErrors"]
        tracks = [entry for entry in frame["animations"] if entry["node"] == "pencil"]
        if tracks:
            trace.append([frame["frame"], tracks[0]["clip"], frame["audioStarts"]])
    assert trace and all(b[0] == a[0]+1 for a,b in zip(trace,trace[1:])), "Incomplete Player timeline"
    decoded = [Path(line.split("Decoded source: ",1)[1]) for line in log.splitlines() if "Decoded source: " in line]
    return trace, decoded


def caption(folder, label, expected):
    with Image.open(folder / "captures" / (label + ".png")) as png:
        image = png.convert("RGB")
        y = 100 + 24 * ["",OPENING,SPOKEN].index(expected)
        actual = image.crop((5,100,178,121))
        ref = image.crop((221,y,394,y+21))
        assert ImageChops.difference(actual,ref).getbbox() is None, (folder,label,expected)
        assert not expected or len(actual.getcolors(173*21)) > 1


def timing_run(package, folder, profile, seconds, interrupted=False, clicks=True):
    steps = [wait(5), click("enter"), wait(5), shot("opening"), wait(29)]
    if clicks:
        probe = dict(op="query", name="game.state")
        steps.extend([probe, click("next"), wait(6), probe, click("next"), wait(4)])
    steps.append(shot("waiting"))
    if not interrupted:
        steps.extend([wait(seconds*60), shot("spoken")])
    trace, decoded = replay(package, folder, profile, steps, 84 if interrupted else seconds*60+215)
    caption(folder,"opening",OPENING)
    caption(folder,"waiting",OPENING)
    motion = next(f for f,clip,_ in trace if clip==1)
    assert any(f < motion and clip==0 for f,clip,_ in trace)
    query_frames = [json.loads(result["value"]) for request, result in zip(steps, read(folder/"validation.json")["steps"])
                    if request["op"] == "query"]
    assert len(query_frames) == (2 if clicks else 0)
    assert all(motion <= state["frame"] < motion+seconds*60 and state["audioStarts"] == 0 for state in query_frames)
    audio = [f for f,_,starts in trace if starts]
    assert all(count <= 1 for _,_,count in trace)
    slot = profile / ("project-"+read(package/"game/project.azureproject")["id"].encode().hex()) / "save-print-read.json"
    assert decoded == [package / "game/assets/ready.wav"]
    if interrupted:
        assert not audio and trace[-1][0] < motion+60*seconds and not slot.exists()
    else:
        caption(folder,"spoken",SPOKEN)
        assert audio[0]-motion == seconds*60, (motion,audio[0],seconds)
        assert read(slot)["payload"] == [1,"print-workshop"]
    changes = [row for i,row in enumerate(trace) if i == 0 or row[1:] != trace[i-1][1:]]
    return dict(motionFrame=motion, voiceFrame=audio[0] if audio else None, fps=60, clicked=clicks,
                clickFrames=[s["frame"] for s in query_frames], lastFrame=trace[-1][0], transitions=changes,
                decoded=[p.name for p in decoded])


def run(install, reader, root):
    root.mkdir(parents=True,exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project, script = fixture(root, reader, ROWS)
    assets = project.parent / "assets"
    editor = install / "bin/AzureRender.exe"
    standard, shorter = "assets:/standard.lua", "assets:/shorter.lua"
    for name in ("standard.lua","shorter.lua"):
        (assets / name).write_text(script, encoding="utf-8")
    with EditorHost(editor, project, root / "author") as host:
        host.edit("script.attach", node="observer", asset=standard)
        host.click("save")
        assert not host.workspace()["dirty"]
    scene = assets / "menu.azurelevel"
    original = digest(scene)
    packages = {}
    with EditorHost(editor, project, root / "reopen") as host:
        host.edit("node.select",id="observer")
        packages["standard"] = publish(host, install, root / "standard")
        assert script.count("seconds=3") == 1
        host.edit("script.write", path=shorter, value=script.replace("seconds=3","seconds=1"))
        host.edit("component.field", type="azure.script", field="asset", value=shorter)
        host.click("save")
        assert digest(scene) != original
        packages["shorter"] = publish(host, install, root / "shorter")
        host.edit("history.undo")
        host.click("save")
        assert digest(scene) == original
    with EditorHost(editor, project, root / "undo-reopen") as host:
        packages["undo"] = publish(host, install, root / "undo")
    for name, package in packages.items():
        scene_data = read(package/"game/assets/menu.azurelevel")
        ref = scene_data["nodes"][0]["components"]["azure.script"]["data"]["asset"]
        assert ref == (shorter if name == "shorter" else standard)
        assert (package/"game/assets"/ref.split("/")[-1]).read_text(encoding="utf-8") == (
            script.replace("seconds=3","seconds=1") if name=="shorter" else script)
    profile = root / "same-profile"
    evidence = {"interrupt":timing_run(packages["standard"],root/"interrupt",profile,3,True),
                "reentered":timing_run(packages["standard"],root/"reentered",profile,3),
                "no-click":timing_run(packages["standard"],root/"no-click",root/"control-profile",3,clicks=False),
                "shorter":timing_run(packages["shorter"],root/"edited",root/"short-profile",1),
                "undo":timing_run(packages["undo"],root/"restored",root/"undo-profile",3)}
    save(root/"summary.json",dict(source="smalltalk_05_001_1", result=evidence, sceneSha256=original,
         manifests={n:digest(p/"game_manifest.json") for n,p in packages.items()}, readerSha256=digest(reader),
         editorSha256=digest(editor),playerSha256=digest(install/"bin/AzurePlayer.exe"),voiceSha256=digest(assets/"ready.wav")))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("install","reader","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    args=parser.parse_args()
    run(args.install.resolve(),args.reader.resolve(),args.output.resolve())
