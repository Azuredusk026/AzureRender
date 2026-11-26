"""Replay the standalone talk button through the common native Player."""
import argparse
import json
from pathlib import Path
import time

import numpy as np
from PIL import Image

from reference_inventory import digest
from test_notes_player import playing
from test_unlock_room_player import save


def verify(player, resources, room, output, structure_only=False):
    document = room / "assets/timer.rml"
    assert 'aria-labelledby="room-talk-label"' in document.read_text(encoding="utf-8")
    if structure_only:
        return
    output.mkdir()
    project = room / "project.azureproject"
    profile = output / "profile"
    save(profile, project, "room-language", [1, 3])
    call = None

    def ready(_, request):
        nonlocal call
        call = request

    with playing(player, project, resources, profile, output / "room", on_ready=ready) as (click, _, _, capture):
        chinese = capture("talk-chinese.png")
        click("room-language-toggle")
        click("room-language-2")
        click("room-language-toggle")
        english = capture("talk-english.png")
        with Image.open(chinese) as zh, Image.open(english) as en:
            box = (53, 653, 123, 685)
            text = lambda frame: np.asarray(frame.convert("RGB").crop(box)).min(axis=2) >= 160
            first, second = text(zh), text(en)
            assert first.sum() >= 30 and second.sum() >= 30 and np.count_nonzero(first != second) >= 36

        call("wait-frames", frames=12)
        before = json.loads(call("query", name="game.state"))["audioStarts"]
        click("room-voice-talk")
        deadline = time.monotonic() + 15
        while True:
            call("wait-frames", frames=5)
            state = json.loads(call("query", name="game.state"))
            if state["audioStarts"] > before:
                break
            assert time.monotonic() < deadline, "Clicking the talk button did not start a room voice"
        caption = capture("talk-caption.png")
        with Image.open(caption) as frame:
            pixels = np.asarray(frame.convert("RGB"))[615:666, 330:940]
            assert np.count_nonzero(np.all(pixels == [25, 35, 44], axis=2)) > 1500
        call("wait-frames", frames=12)
    report = {"playerSHA256": digest(player), "documentSHA256": digest(document),
              "audioStartsBefore": before, "audioStartsAfter": state["audioStarts"],
              "languageCaptureSHA256": [digest(chinese), digest(english)], "captionSHA256": digest(caption)}
    (output / "talk-button.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--structure-only", action="store_true")
    verify(**vars(parser.parse_args()))
