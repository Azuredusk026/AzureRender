"""Edit an environment cutoff and exercise its production access policy in the Player."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
from datetime import datetime, timedelta, timezone
import os
from pathlib import Path
import subprocess
import time

from PIL import Image, ImageChops, ImageDraw
from editor_test_host import EditorHost
from test_editor_reply_locales import click, component, write_tone
from test_editor_story_choice import digest, prepare, read, save

STAMP = "%Y%m%d%H%M%S"
CONTROL = "Hill window"
LOCKED = "Seasonal window - locked"
OPEN = "Pond window"


def landscape(path, sky, hills, water):
    image = Image.new("RGB", (160, 72), sky)
    paint = ImageDraw.Draw(image)
    paint.polygon([(0, 49), (42, 12), (88, 45), (122, 25), (160, 48), (160, 72), (0, 72)], fill=hills)
    paint.polygon([(0, 51), (160, 48), (160, 72), (0, 72)], fill=water)
    image.save(path)


def fixture(root, rule, cutoff):
    project = prepare(root)
    assets = project.parent / "assets"
    config = read(project)
    actions = ["show", "pond", "hill"]
    config["runtime"]["input"].update({action: [] for action in actions})
    save(project, config)
    level = read(assets / "menu.azurelevel")
    node = level["nodes"][0]
    node["components"]["azure.script"] = component("azure.script", asset="assets:/settings/windows.lua")
    node["components"]["azure.audio-source"] = component("azure.audio-source", asset="", volume=.25,
                                                         autoplay=False, loop=True)
    save(assets / "menu.azurelevel", level)
    (assets / "settings").mkdir()
    lua = ('local environment_access = {{ "scenario", "sketch-complete", "' + cutoff + '", "Pond" },' +
           '{ "always", "", "", "Hill" }}\n' + rule.read_text(encoding="utf-8") + """
local access, active
local function selectWindow(id)
    if access:state(id) ~= "open" then return end
    if active ~= id then
        self:set("azure.audio-source", "asset", id == 1 and "assets:/pond.wav" or "assets:/hill.wav")
        self:audio_play()
        active = id
    end
    self:ui_visible("view-pond", id == 1)
    self:ui_visible("view-hill", id == 2)
    self:ui_text("detail", id == 1 and "Pond selected" or "Hill selected")
end
function update()
    if not access then
        access = new_ambient_access()
        self:ui_visible("options", false)
        self:ui_visible("view-pond", false)
        self:ui_visible("view-hill", false)
    end
    if self:pressed("show") then
        access:refresh()
        local kind = access:state(1)
        self:ui_visible("options", true)
        self:ui_visible("pond", kind ~= "expired")
        self:ui_text("pond", kind == "open" and "Pond window" or "Seasonal window - locked")
        self:ui_text("detail", "Choose a window")
        self:try_write_save("window-clock", {self:local_datetime()})
    end
    if self:pressed("pond") then
        if access:state(1) == "locked" then self:ui_text("detail", "Finish the sketch")
        else selectWindow(1) end
    elseif self:pressed("hill") then selectWindow(2) end
end
""")
    (assets / "settings/windows.lua").write_text(lua, encoding="utf-8")
    landscape(assets / "pond.png", "#88d8ce", "#35735f", "#368ca4")
    landscape(assets / "hill.png", "#ffd89a", "#a8673d", "#714632")
    write_tone(assets / "pond.wav", 440)
    write_tone(assets / "hill.wav", 660)
    references = [LOCKED, OPEN, "", CONTROL, "Finish the sketch", "Pond selected", "Hill selected", "Choose a window"]
    sheet = "".join(f'<div class="line" style="top:{100+i*27}px">{text}</div>' for i, text in enumerate(references))
    (assets / "menu.rml").write_text('<rml><head><style>body { font-family:LatoLatin; margin:0px; } '
        '.line, button { position:absolute; left:10px; width:240px; height:25px; padding:0px; '
        'margin:0px; border-width:0px; text-align:left; font-size:16px; color:#ffffff; background-color:#253040; } '
        'img { position:absolute; left:280px; top:48px; width:160px; height:72px; }'
        '</style></head><body><button id="show" data-action="show" style="left:280px;top:8px">Windows</button>'
        '<div id="options"><div class="line" style="top:8px"></div>'
        '<button id="pond" data-action="pond" style="top:8px"></button>'
        '<button id="hill" data-action="hill" style="top:35px">Hill window</button></div>'
        '<div class="line" id="detail" style="top:62px"></div>'
        '<img id="view-pond" src="pond.png"/><img id="view-hill" src="hill.png"/>' + sheet + '</body></rml>',
        encoding="utf-8")
    return project


def field_matches(image, top, reference):
    indices = {LOCKED: 0, OPEN: 1, "": 2, CONTROL: 3, "Finish the sketch": 4,
               "Pond selected": 5, "Hill selected": 6, "Choose a window": 7}
    def pixels(y):
        return image.crop((11, y, 249, y+24)).convert("RGB")
    expected = pixels(100 + 27 * indices[reference])
    actual = pixels(top)
    assert ImageChops.difference(actual, expected).getbbox() is None, (top, reference)
    if reference:
        assert len(actual.getcolors(238*24)) > 1, reference


def player_run(player, project, folder, offset, choice, route, granted=False):
    folder.mkdir()
    profile = folder / "profile"
    slot = profile / ("project-" + read(project)["id"].encode().hex())
    if granted:
        slot.mkdir(parents=True)
        save(slot / "save-room-unlocks.json", dict(schemaVersion=1, payload=[1, ["sketch-complete"], []]))
    wait = dict(op="wait-frames", frames=5)
    steps = [wait, click("show"), wait, dict(op="screenshot", label="options"), wait]
    for index, action in enumerate(route):
        steps.extend([click(action), wait, dict(op="query", name="game.state"),
                      dict(op="screenshot", label=f"step-{index}"), wait])
    save(folder / "steps.json", dict(schemaVersion=1, steps=steps))
    # The Windows C runtime interprets the TZ offset as hours west of UTC.
    env = dict(os.environ, TZ=f"AZR{-offset:+03d}")
    command = [player, "--project", project, "--resource-root", folder, "--save-root", profile,
               "--width", "640", "--height", "352", "--fixed-frame-step", "--smoke-frames", "120",
               "--validation-script", folder / "steps.json", "--validation-report", folder / "validation.json",
               "--runtime-report", folder / "runtime.json"]
    with (folder / "player.log").open("wb") as log:
        subprocess.run(command, cwd=folder, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=120, check=True)
    report = read(folder / "validation.json")
    assert report["passed"], [s for s in report["steps"] if not s["passed"]]
    with Image.open(folder / "captures/options.png") as image:
        field_matches(image, 8, choice)
        field_matches(image, 35, CONTROL)
        field_matches(image, 62, "Choose a window")
    observations = []
    sound_starts, active = 0, None
    states = [read_state["value"] for req, read_state in zip(steps, report["steps"]) if req["op"] == "query"]
    for index, (action, value) in enumerate(zip(route, states)):
        state = json.loads(value)
        assert not state["scriptErrors"] and not state["presentationErrors"] and not state["loadError"], state
        locked = action == "pond" and choice == LOCKED
        detail = "Finish the sketch" if locked else ("Pond selected" if action == "pond" else "Hill selected")
        with Image.open(folder / f"captures/step-{index}.png") as image:
            field_matches(image, 62, detail)
        if not locked and active != action:
            sound_starts += 1
            active = action
        assert state["audioStarts"] == sound_starts, (action, state)
        observations.append(dict(action=action, detail=detail, starts=sound_starts))
    assert len(observations) == len(route)
    clock, = read(slot / "save-window-clock.json")["payload"]
    log = (folder / "player.log").read_text(encoding="utf-8")
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    assert read(folder / "runtime.json")["uiDrawCalls"] > 0
    return dict(time=clock, childTZ=env["TZ"], visibleSeasonal=choice, control=CONTROL, selections=observations)


def reimport(host, ref, fingerprint):
    job = host.edit("asset.reimport", asset=ref, settings={}, baseFingerprint=fingerprint)["task"]
    deadline = time.monotonic() + 30
    while True:
        host.frames()
        status = next(t for t in host.edit("tasks.describe") if t["id"] == job)
        if status["state"] != "running":
            break
        assert time.monotonic() < deadline
    assert status["state"] == "completed", status


def run(editor, player, rule, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    utc = datetime.now(timezone.utc)
    old, new = [(utc + timedelta(hours=h)).strftime(STAMP) for h in (-3, 2)]
    project = fixture(root, rule, old)
    baseline = player_run(player, project, root / "baseline", 0, "", ["hill"])
    ref = "assets:/settings/windows.lua"
    script = project.parent / "assets/settings/windows.lua"
    before = digest(script)
    with EditorHost(editor, project, root / "edit") as host:
        host.edit("node.select", id="observer")
        original = host.edit("asset.inspect", asset=ref)
        text = script.read_text(encoding="utf-8")
        assert text.count(old) == 1
        script.write_text(text.replace(old, new), encoding="utf-8")
        host.edit("content.directory", mount="assets", path="settings", refresh=True)
        updated = host.edit("asset.inspect", asset=ref)
        assert updated["id"] == original["id"] and updated["fingerprint"] != original["fingerprint"]
        reimport(host, ref, updated["fingerprint"])
        host.edit("script.reload", backend="lua")
        host.click("save")
        assert not host.workspace()["dirty"]
    with EditorHost(editor, project, root / "reopen") as host:
        assert host.edit("asset.inspect", asset=ref)["fingerprint"] == updated["fingerprint"]
        assert not host.workspace()["dirty"]
    assert script.read_text(encoding="utf-8") == text.replace(old, new)
    early = player_run(player, project, root / "before", 0, LOCKED, ["pond", "hill"])
    late = player_run(player, project, root / "after", 6, "", ["hill"])
    owned = player_run(player, project, root / "owned", 6, OPEN, ["pond", "hill"], granted=True)
    assert old < baseline["time"] < new and old < early["time"] < new < late["time"] and new < owned["time"]
    save(root / "summary.json", dict(source="Brook", ruleSha256=digest(rule), oldCutoff=old, newCutoff=new,
         beforeSha256=before, afterSha256=digest(script), baseline=baseline, early=early, late=late, granted=owned,
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("editor", "player", "rule", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    run(args.editor.resolve(), args.player.resolve(), args.rule.resolve(), args.output.resolve())
