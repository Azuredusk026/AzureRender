"""Edit one timed-reply caption and compare rendered Player subtitles in seven locales."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import wave

from PIL import Image, ImageChops
from editor_test_host import EditorHost
from test_editor_story_choice import digest, prepare, read, save

SOURCE = "clickheroine_work_morning_001"
LINES = {"En": "The pencil is ready.", "Ja": "鉛筆の用意ができました。", "Ko": "연필을 준비했어요.",
         "Pt": "O lápis está pronto.", "Ru": "Карандаш готов.", "ZhHans": "铅笔准备好了。", "ZhHant": "鉛筆準備好了。"}
EDITED = "Vamos abrir o caderno."


def component(kind, **data):
    return {"type": kind, "version": 1, "data": data}


def write_tone(path, frequency):
    with wave.open(str(path), "wb") as file:
        file.setparams((1, 2, 16000, 0, "NONE", ""))
        file.writeframes(b"".join(struct.pack("<h", round(6500 * math.sin(2 * math.pi * frequency * i / 16000)))
                                  for i in range(4800)))


def fixture(root):
    project = prepare(root)
    assets = project.parent / "assets"
    config = read(project)
    actions = ["work", "talk"] + ["language-" + code for code in LINES]
    config["runtime"]["input"].update({action: [] for action in actions})
    save(project, config)
    level = read(assets / "menu.azurelevel")
    node = level["nodes"][0]
    node["components"]["azure.script"] = component("azure.script", asset="assets:/reply.lua")
    node["components"]["azure.audio-source"] = component("azure.audio-source", asset="assets:/reply.wav",
                                                        volume=.35, loop=False, autoplay=False, enabled=True)
    for code, line in LINES.items():
        level["nodes"].append({"id": "caption-" + code, "components": {
            "azure.transform": node["components"]["azure.transform"],
            "azure.interactable": component("azure.interactable", prompt=line)}})
    save(assets / "menu.azurelevel", level)
    write_tone(assets / "reply.wav", 440)
    (assets / "reply.lua").write_text("""
local language, working = "En", false
local languages = {"En", "Ja", "Ko", "Pt", "Ru", "ZhHans", "ZhHant"}
function update(dt)
    if self:pressed("work") then working = true end
    for _, code in ipairs(languages) do
        if self:pressed("language-" .. code) then
            language = code
            self:ui_text("subtitle", "...")
        end
    end
    if working and self:pressed("talk") then
        local row = self:find("caption-" .. language)
        self:ui_text("subtitle", row:get("azure.interactable", "prompt"))
        self:try_audio_play()
    end
end
""", encoding="utf-8")
    buttons = "".join(f'<button id="{action}" data-action="{action}" style="left: {6+i*65}px">{action.removeprefix("language-")}</button>'
                      for i, action in enumerate(actions))
    # The fixed proof sheet is independent of the editable nodes and the runtime language selection.
    references = "".join(f'<div class="line" style="top: {100+i*32}px">{line}</div>'
                         for i, line in enumerate([*LINES.values(), EDITED]))
    (assets / "menu.rml").write_text('<rml><head><style>body { font-family: LatoLatin; margin: 0px; } '
        'button { position: absolute; top: 5px; width: 57px; height: 25px; background-color: #274050; color: white; } '
        '.line { position: absolute; left: 10px; width: 460px; height: 30px; font-size: 18px; '
        'color: #ffffff; background-color: #16232f; } </style></head><body>' + buttons +
        '<div class="line" id="subtitle" style="top: 52px">...</div>' + references + '</body></rml>', encoding="utf-8")
    return project


def captions(project):
    level = read(project.parent / "assets/menu.azurelevel")
    return {n["id"][8:]: n["components"]["azure.interactable"]["data"]["prompt"]
            for n in level["nodes"] if n["id"].startswith("caption-")}


def click(action):
    return {"op": "input", "domain": "game-ui", "event": {"action": "click", "target": action}}


def playback(player, project, folder, expected, sound="reply.wav", missing=False):
    folder.mkdir()
    wait = {"op": "wait-frames", "frames": 4}
    steps = [wait, click("work"), wait]
    for code in expected:
        steps.extend([click("language-" + code), wait, click("talk"), wait,
                      {"op": "query", "name": "game.state"}, {"op": "screenshot", "label": code}, wait])
    save(folder / "steps.json", {"schemaVersion": 1, "steps": steps})
    command = [player, "--project", project, "--resource-root", folder, "--width", "640", "--height", "384",
               "--validation-script", folder / "steps.json", "--validation-report", folder / "validation.json",
               "--runtime-report", folder / "runtime.json", "--smoke-frames", "240", "--fixed-frame-step"]
    with (folder / "player.log").open("wb") as log:
        subprocess.run(command, cwd=folder, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    result = read(folder / "validation.json")
    assert result["passed"], [s for s in result["steps"] if not s["passed"]]
    states = [json.loads(step["value"]) for request, step in zip(steps, result["steps"]) if request["op"] == "query"]
    assert len(states) == len(expected)
    rows = {}
    reference = [*LINES.values(), EDITED]
    for index, ((code, line), state) in enumerate(zip(expected.items(), states), 1):
        assert not state["scriptErrors"] and not state["loadError"], state
        assert state["audioStarts"] == (0 if missing else index), state
        assert bool(state["presentationErrors"]) == missing, state
        with Image.open(folder / "captures" / (code + ".png")) as image:
            def pixels(top):
                return image.crop((12, top, 464, top+29)).convert("RGB")
            actual = pixels(52)
            matches = [text for i, text in enumerate(reference)
                       if ImageChops.difference(actual, pixels(100+32*i)).getbbox() is None]
            assert matches == [line], (code, line, matches, image.size)
            actual.save(folder / (code + "-subtitle.png"))
        rows[code] = dict(text=line, starts=state["audioStarts"], diagnostics=state["presentationErrors"])
    log = (folder / "player.log").read_text(encoding="utf-8")
    clips = [Path(line.split("Decoded source: ", 1)[1]) for line in log.splitlines() if "Decoded source: " in line]
    assert clips == ([] if missing else [project.parent / "assets" / sound]), clips
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    assert read(folder / "runtime.json")["uiDrawCalls"] > 0
    return rows


def run(editor, player, output):
    output.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    project = fixture(output)
    baseline = playback(player, project, output / "before", LINES)
    updated = dict(LINES, Pt=EDITED)
    with EditorHost(editor, project, output / "edit") as host:
        host.edit("node.select", id="caption-Pt")
        host.edit("component.field", type="azure.interactable", field="prompt", value=EDITED)
        assert host.workspace()["dirty"]
        host.click("save")
        assert not host.workspace()["dirty"]
    assert captions(project) == updated
    saved = digest(project.parent / "assets/menu.azurelevel")
    with EditorHost(editor, project, output / "reopen") as host:
        host.edit("node.select", id="caption-Pt")
        assert not host.workspace()["dirty"]
    assert digest(project.parent / "assets/menu.azurelevel") == saved
    after = playback(player, project, output / "after", updated)
    save(output / "summary.json", dict(sourceGroup=SOURCE, sourceRow=1696, fixtureBand="morning",
         editorSha256=digest(editor), playerSha256=digest(player), voiceSha256=digest(project.parent/"assets/reply.wav"),
         savedScene=saved, before=baseline, after=after))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("editor", "player", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    run(args.editor.resolve(), args.player.resolve(), args.output.resolve())
