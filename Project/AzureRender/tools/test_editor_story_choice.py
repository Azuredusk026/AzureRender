"""Replay a locally authored looping choice in the installed editor and Player."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

from editor_test_host import EditorHost


def save(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def prepare(root):
    sample = Path(__file__).resolve().parents[1] / "assets_public/scene_inspector"
    project = root / "小剧场"
    shutil.copytree(sample, project, ignore=shutil.ignore_patterns(".azure"))
    assets = project / "assets"
    config = project / "project.azureproject"
    data = read(config)
    data.update(name="Archive Desk", startupScene="assets:/menu.azurelevel")
    data["runtime"]["input"].update(retell=[49], finish=[50], back=[82])
    save(config, data)
    template = read(assets / "inspection.azurelevel")
    for scene, label in [("menu", "1. Hear again   2. Finish"), ("echo", "R. Return to choices"),
                         ("draft", "Draft ending"), ("archive", "Archive unlocked")]:
        level = dict(template, id=scene)
        controller, prop = json.loads(json.dumps(template["nodes"][:2]))
        prop["components"].pop("azure.script")
        prop["components"].pop("azure.interactable")
        controller["components"]["azure.game-ui"] = {
            "type": "azure.game-ui", "version": 1, "data": {"asset": f"assets:/{scene}.rml"}}
        if scene == "echo":
            controller["components"]["azure.script"] = {
                "type": "azure.script", "version": 1, "data": {"asset": "assets:/back.lua"}}
        level["nodes"] = [controller, prop]
        save(assets / (scene + ".azurelevel"), level)
        hud = (Path(__file__).resolve().parents[1] / "assets_public/gameplay/assets/hud.rml").read_text(encoding="utf-8")
        (assets / (scene + ".rml")).write_text(hud.split("<body>")[0] +
            '<body><div id="panel">' + label + '</div></body></rml>', encoding="utf-8")
    (assets / "back.lua").write_text('function update(dt)\n'
        '  if self:pressed("back") then self:load_level("assets:/menu.azurelevel") end\nend\n', encoding="utf-8")
    (assets / "choice.lua").write_text('function update(dt)\n'
        '  if self:pressed("retell") then self:load_level("assets:/echo.azurelevel")\n'
        '  elseif self:pressed("finish") then self:load_level("assets:/draft.azurelevel") end\nend\n', encoding="utf-8")
    return config


def play(engine, project, directory, keys, expected_scene, revision):
    directory.mkdir()
    events = []
    for frame, key in keys:
        events.extend([dict(frame=frame, action="key", key=key, down=True),
                       dict(frame=frame+1, action="key", key=key, down=False)])
    inputs = directory / "input.json"
    report = directory / "runtime.json"
    save(inputs, dict(schemaVersion=1, actions=events))
    command = [engine / "bin/AzurePlayer.exe", "--project", project, "--game-actions", inputs,
               "--width", "640", "--height", "360", "--fixed-frame-step", "--smoke-frames", "40",
               "--runtime-report", report]
    with (directory / "player.log").open("wb") as log:
        subprocess.run(command, cwd=directory, stdout=log, stderr=subprocess.STDOUT, timeout=120, check=True)
    result = read(report)
    log = (directory / "player.log").read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log and "Validation Error" not in log and "VUID-" not in log
    assert not result["scriptErrors"] and not result["presentationErrors"]
    assert result["scene"] == expected_scene and result["levelRevision"] == revision, (result["scene"], result["levelRevision"])
    assert result["uiDrawCalls"] > 0 and result["replayedActions"] == len(events)
    return result


def reveal_script(host):
    host.click("tool.scripts")
    target = "script.reveal.azure.script"
    for _ in range(8):
        widgets = host.workspace()["widgets"]
        _, top, _, height = widgets["panelrect.scripts"]
        _, y, _, button_height = widgets[target]
        if top + 24 <= y and y + button_height <= top + height:
            host.click(target)
            return
        host.call("input", event=dict(action="mouse", target="panelrect.scripts", down=False))
        host.frames()
        host.call("input", event=dict(action="wheel", y=-3 if y > top + 24 else 3))
        host.frames()
    raise AssertionError("Script locator did not scroll into view")


def run(engine, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project = prepare(root)
    editor = engine / "bin/AzureRender.exe"
    script = project.parent / "assets/choice.lua"
    menu = project.parent / "assets/menu.azurelevel"
    with EditorHost(editor, project, root / "attach") as host:
        host.edit("script.attach", node="observer", asset="assets:/choice.lua")
        host.click("save")
        assert not host.workspace()["dirty"]
    play(engine, project, root / "baseline", [(6, 50)], "draft", 2)
    before = digest(script)
    with EditorHost(editor, project, root / "edit") as host:
        host.edit("node.select", id="observer")
        reveal_script(host)
        record = host.edit("asset.inspect", asset="assets:/choice.lua")
        assert host.workspace()["contentNavigation"]["selected"] == [record["id"]]
        source = script.read_text(encoding="utf-8")
        assert source.count("assets:/draft.azurelevel") == 1
        script.write_text(source.replace("assets:/draft.azurelevel", "assets:/archive.azurelevel"), encoding="utf-8")
        host.edit("content.directory", refresh=True)
        refreshed = host.edit("asset.inspect", asset="assets:/choice.lua")
        assert refreshed["fingerprint"] != record["fingerprint"] and not refreshed["activeChanged"]
        host.edit("script.reload", backend="lua")
        host.edit("node.rename", value="Choice controller")
        host.click("save")
        assert not host.workspace()["dirty"]
    saved = digest(menu)
    with EditorHost(editor, project, root / "reopen") as host:
        host.edit("node.select", id="observer")
        assert host.workspace()["selectedName"] == "Choice controller"
        reveal_script(host)
        assert host.workspace()["contentNavigation"]["selected"] == [record["id"]]
        assert host.edit("asset.inspect", asset="assets:/choice.lua")["fingerprint"] == refreshed["fingerprint"]
    assert digest(menu) == saved and digest(script) != before
    controller = next(n for n in read(menu)["nodes"] if n["id"] == "observer")
    assert controller["components"]["azure.script"]["data"]["asset"] == "assets:/choice.lua"
    outcomes = {}
    for name, keys, scene, rev in [("revisit", [(6,49),(16,82),(26,49)], "echo", 4),
                                    ("finish", [(6,49),(16,82),(26,50)], "archive", 4)]:
        result = play(engine, project, root / name, keys, scene, rev)
        outcomes[name] = dict(scene=result["scene"], revision=result["levelRevision"], inputs=result["replayedActions"])
    save(root / "summary.json", dict(scriptBefore=before, scriptAfter=digest(script), savedMenu=saved,
        editorSha256=digest(editor), playerSha256=digest(engine/"bin/AzurePlayer.exe"),
        fingerprintBefore=record["fingerprint"], fingerprintAfter=refreshed["fingerprint"],
        baselineScene="draft", outcomes=outcomes))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    run(args.install.resolve(), args.output.resolve())
