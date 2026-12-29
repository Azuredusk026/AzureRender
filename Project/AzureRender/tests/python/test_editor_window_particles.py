"""Publish an authored particle rate and measure prewarming, expiry and respawn in Player."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import subprocess

from PIL import Image, ImageChops
from editor_test_host import EditorHost
from test_editor_reply_locales import click, component
from project_data import digest, read, save
from test_editor_story_timing import publish, shot
from test_editor_window_rotation import FIXTURE, base_project, mesh, node, play, wait

ROOM_COMMIT = "813ce0e680bc53793fe19489f017ebf24e537a86"
RULE = "Project/AzureRender/examples/npr-room/assets/sweets-window.lua"


def prepare_project(root):
    project, assets, level = base_project(root)
    mesh(assets / "chocolate.gltf", [[(-1.5, -.9), (1.2, -.9), (1.5, .3), (.8, 1), (-1.5, .8)]],
         (.85, .32, .13))
    level["resources"].append(dict(id="chocolate", asset="assets:/chocolate.gltf"))
    level["nodes"].append(dict(id="emitter", parentId="", components={
        "azure.transform": component("azure.transform", translation=[.65,.8,-1],
                                     rotation=[0,65,0], scale=[.027]*3)}))
    for i in range(1, 4):
        level["nodes"].append(node(f"chocolate-{i}", "chocolate", [0,0,0], "emitter"))
    save(assets / "menu.azurelevel", level)
    rule = subprocess.check_output(["git", "show", f"{ROOM_COMMIT}:{RULE}"], cwd=FIXTURE).decode()
    controller = (FIXTURE / "chocolate.lua").read_text(encoding="utf-8")
    script = assets / "particles.lua"
    script.write_text("local rate = .01\n" + rule + "\n" + controller, encoding="utf-8")
    return project, script


def check(slot, visit, label, at=None):
    seconds, rows = read(slot / f"save-emitter-{visit}-{label}.json")["payload"]
    assert len(rows) == 3
    if at is not None:
        assert abs(seconds-at) < .018, (label, seconds, at)
    for i, (visible, pos, rot, scale) in enumerate(rows):
        age = (i/.015 + seconds) % 200
        assert visible == (age < 140 and label != "off"), (label,i,seconds,visible)
        if visible:
            assert abs(pos[0]) < 1e-5 and abs(pos[1]) <= .50001
            assert abs(pos[2] + .4*age) < .0001, (label,i,pos,age)
            assert 2 <= scale[0] <= 3 and scale[0] == scale[1] == scale[2]
            assert 19.999 <= rot[0] <= 45.001 and -.031 <= rot[1] <= .121 and 89.999 <= rot[2] <= 100.001
    return dict(seconds=seconds, visible=[row[0] for row in rows], z=[row[1][2] for row in rows],
                rotation=[row[2] for row in rows], scale=[row[3][0] for row in rows])


def run(install, root):
    root.mkdir(parents=True,exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project, script = prepare_project(root)
    editor = install / "bin/AzureRender.exe"
    draft = script.read_text(encoding="utf-8")
    final = draft.replace("local rate = .01\n", "local rate = .015\n", 1)
    with EditorHost(editor, project, root / "author") as host:
        host.edit("script.attach",node="observer",asset="assets:/particles.lua")
        host.edit("script.write",path="assets:/particles.lua",value=final)
        host.click("save")
    assert script.read_text(encoding="utf-8") == final
    with EditorHost(editor, project, root / "reopen") as host:
        package = publish(host, install, root / "published")
    assert digest(package / "game/assets/particles.lua") == digest(script)
    steps = [wait(4),shot("hidden"),click("menu"),wait(2),click("toggle"),wait(2),shot("entered"),
             wait(29),shot("expired"),wait(240),shot("respawn"),click("toggle"),wait(2),shot("off"),
             click("toggle"),wait(2),shot("reentered")]
    player = root / "player"
    slot = play(package, player, root / "profile", steps, 330)
    result = {label:check(slot,1,label,seconds) for label,seconds in [
        ("start",0),("drift",5),("expired",7),("respawn",67),("off",None)]}
    result["reentered"] = check(slot,2,"start",0)
    assert result["start"]["rotation"] == result["drift"]["rotation"]
    assert result["start"]["scale"] == result["drift"]["scale"]
    def crop(label):
        with Image.open(player / "captures" / (label+".png")) as image:
            return image.convert("RGB").crop((150,15,625,350))
    for label in ("entered","expired","respawn","reentered"):
        assert ImageChops.difference(crop("hidden"),crop(label)).getbbox(), label
    assert not ImageChops.difference(crop("hidden"),crop("off")).getbbox()
    save(root / "summary.json",dict(sourceCommit=ROOM_COMMIT,sourcePath=RULE,
         sourceEmitter="m_env_chocolate_1",scene=22,transform=7597,renderer=9667,
         rate=.015,draftRate=.01,lifeSeconds=140,unitsPerSecond=.4,observations=result,
         manifest=digest(package/"game_manifest.json"),script=digest(script),
         editor=digest(editor),player=digest(package/"bin/AzurePlayer.exe")))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("install","output"):
        parser.add_argument("--"+name,type=Path,required=True)
    args = parser.parse_args()
    run(args.install.resolve(), args.output.resolve())
