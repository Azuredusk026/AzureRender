"""Verify the notebook actions on the assembled production room."""
import argparse
import json
import time
from pathlib import Path

import numpy as np
from PIL import Image
from test_notes_player import playing, saved, verify_notes
from test_pomodoro_runtime import run as run_lua
from reference_inventory import digest


def paper_edges(image, colour):
    pixels = np.asarray(image.convert("RGB"), dtype=float)
    mask = np.max(np.abs(pixels - colour), axis=2) <= 5
    left = []
    for y in (360, 400, 440, 480, 520):
        gaps = np.flatnonzero(~mask[y, 930:1051])
        left.append(930 + int(gaps[-1]) + 1)
    bottom = []
    for x in (1030, 1050, 1110, 1140):
        gaps = np.flatnonzero(~mask[485:610, x])
        bottom.append(485 + int(gaps[0]) - 1)
    return [int(np.median(left)), int(np.median(bottom))]


def verify_preview(editor, room, output):
    from editor_test_host import EditorHost

    with EditorHost(editor, room / "project.azureproject", output) as host:
        host.edit("preview.play")
        deadline = time.monotonic() + 120
        while True:
            state = json.loads(host.query("game.state"))
            assert not (state["scriptErrors"] or state["presentationErrors"] or state["loadError"])
            if state["levelReference"] == "assets:/room.azurelevel" and not state["loading"]:
                break
            assert time.monotonic() < deadline, state
            time.sleep(.2)
        for target in ("notes-toggle", "notebook-row-1", "note-text"):
            host.call("input", domain="game-ui", event={"action": "click", "target": target})
            host.frames(16)
        for down in (True, False):
            host.call("input", domain="game-ui", event={"action": "key", "key": 263, "down": down})
        host.call("input", domain="game-ui", event={"action": "click", "target": "notebook-close"})
        host.frames()
        host.edit("preview.stop")
        assert host.workspace()["previewMode"] == "edit"
    return {"editorSHA256": digest(editor), "focus": "note-text", "stopMode": "edit"}


def verify(player, resources, room, reference, output):
    output.mkdir()
    document = (room / "assets/timer.rml").read_text(encoding="utf-8")
    assert 'id="notebook-close"' in document, "The player must have a close button on the notebook."
    descriptor = json.loads((room / "project.azureproject").read_bytes())
    assert all(f"notebook-select-{i}" in descriptor["runtime"]["input"] for i in range(1, 11))
    fixture = Path(__file__).resolve().parents[2] / "examples/npr-room/tests/notebook-list.lua"
    run_lua(player.with_name("lua.dll"), [room / "assets/notes.lua", fixture])
    control = {}

    def ready(window, call):
        control["call"] = call

    with playing(player, room / "project.azureproject", resources, output / "profile",
                 output / "player", on_ready=ready) as (click, press, type_text, capture):
        click("notes-toggle")
        control["call"]("wait-frames", frames=24)
        click("note-new")
        click("note-text")
        type_text("第二页")
        click("notebook-row-1")
        click("note-text")
        type_text("第一页")
        click("notebook-close")
        pages = saved(output / "profile")[2]
        assert pages == [[1, "新页面", "第一页"], [2, "新页面", "第二页"]], pages
        closed = capture("closed.png")
        click("notes-toggle")
        control["call"]("wait-frames", frames=24)
        opened = capture("opened.png")
        # Recovery captured the 1280x720 client in a 150%-DPI window.
        with Image.open(reference) as image:
            assert image.size == (856, 511)
            original = image.convert("RGB").crop((1, 30, 854, 510)).resize((1280, 720))
        original.save(output / "recovery-client.png")
        # The flat paper to the right of the text has the same native colour.
        box = (1010, 395, 1140, 515)
        def paper(image):
            return np.median(np.asarray(image.convert("RGB").crop(box)), axis=(0, 1))
        with Image.open(opened) as actual, Image.open(closed) as before:
            source = paper(original)
            result = paper(actual)
            assert max(abs(source - result)) <= 6, (source, result)
            assert np.linalg.norm(paper(before) - result) > 10
            reference_edges, actual_edges = paper_edges(original, source), paper_edges(actual, result)
            assert all(abs(a-b) <= 4 for a, b in zip(reference_edges, actual_edges)), (reference_edges, actual_edges)
    edits = verify_notes(player, room / "project.azureproject", resources, output / "edit-regression", new_page_title="新页面")
    preview = verify_preview(player.with_name("AzureRender.exe"), room, output / "editor")
    report = {"preview": preview, "editing": edits, "playerSHA256": digest(player), "documentSHA256": digest(room / "assets/timer.rml"),
              "referenceSHA256": digest(reference), "roomPanel": digest(opened), "paperSample": box,
              "recoveryLeftBottom": reference_edges, "playerLeftBottom": actual_edges,
              "recoveryRGB": source.tolist(), "playerRGB": result.tolist(), "pages": pages}
    (output / "notebook-surface.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("player", "resources", "room", "reference", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    verify(**vars(parser.parse_args()))
