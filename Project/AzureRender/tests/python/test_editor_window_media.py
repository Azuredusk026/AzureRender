"""Reimport one window's scenery and tone, then verify their identities at every switch."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import shutil

from PIL import Image, ImageChops
from editor_test_host import EditorHost
from test_editor_reply_locales import write_tone
from test_editor_story_choice import digest, save
from test_editor_window_deadline import OPEN, landscape, player_run, reimport


def records(host):
    result = {}
    for name in ("pond.png", "pond.wav", "hill.png", "hill.wav"):
        item = host.edit("asset.inspect", asset="assets:/" + name)
        result[name] = {"id": item["id"], "fingerprint": item["fingerprint"]}
    return result


def run(editor, player, source, output):
    output.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    root = output / "小剧场"
    shutil.copytree(source.parent, root, ignore=shutil.ignore_patterns(".azure"))
    project, assets = root / source.name, root / "assets"
    script_hash = digest(assets / "settings/windows.lua")
    with EditorHost(editor, project, output / "original") as host:
        before = records(host)
    old_hashes = {name: digest(assets/name) for name in before}
    landscape(assets / "pond.png", "#a3c9fd", "#5d669d", "#384078")
    write_tone(assets / "pond.wav", 784)
    with EditorHost(editor, project, output / "reimport") as host:
        edited = records(host)
        for name in before:
            assert before[name]["id"] == edited[name]["id"]
            changed = name in ("pond.png", "pond.wav")
            assert (edited[name]["fingerprint"] != before[name]["fingerprint"]) == changed
            assert (digest(assets / name) != old_hashes[name]) == changed
            if changed:
                reimport(host, "assets:/" + name, edited[name]["fingerprint"])
        host.click("save")
        assert not host.workspace()["dirty"]
    with EditorHost(editor, project, output / "reopen") as host:
        assert records(host) == edited
    route = ["pond", "hill", "pond", "pond", "hill"]
    folder = output / "player"
    state = player_run(player, project, folder, 6, OPEN, route, granted=True)
    log = (folder / "player.log").read_text(encoding="utf-8")
    loaded = [Path(line.split("Decoded source: ", 1)[1]) for line in log.splitlines() if "Decoded source: " in line]
    assert loaded == [assets / (name + ".wav") for name in ("pond", "hill", "pond", "hill")], loaded
    rows = []
    for i, (window, step) in enumerate(zip(route, state["selections"])):
        with Image.open(folder / f"captures/step-{i}.png") as shot:
            crop = shot.convert("RGB").crop((280, 48, 440, 120))
        matches = []
        for name in ("pond", "hill"):
            with Image.open(assets / (name + ".png")) as candidate:
                if ImageChops.difference(crop, candidate.convert("RGB")).getbbox() is None:
                    matches.append(name)
        assert matches == [window], (window, matches)
        audio = loaded[step["starts"]-1]
        assert audio.stem == window
        rows.append(dict(window=window, background=window+".png", audio=audio.name, starts=step["starts"]))
    assert digest(assets / "settings/windows.lua") == script_hash
    save(output / "summary.json", dict(source="DeepSea", recordsBefore=before, recordsAfter=edited, before=old_hashes,
         after={name: digest(assets/name) for name in before}, route=rows, scriptSha256=script_hash,
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("editor", "player", "project", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    run(args.editor.resolve(), args.player.resolve(), args.project.resolve(), args.output.resolve())
