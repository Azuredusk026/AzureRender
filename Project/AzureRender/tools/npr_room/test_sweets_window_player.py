"""Replay source case 22 through the normal ambient menu and an independently reopened room."""
import argparse
import json
from pathlib import Path
import sys
import time

import numpy as np
from PIL import Image
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from reference_inventory import digest
from test_notes_player import playing
from test_purchase_room_player import expect_hidden
from test_story_player import slot
from test_unlock_room_player import save


def verify(player, resources, room, output):
    output.mkdir()
    project = room / "project.azureproject"
    receipt = json.loads((room / "sweets-window-receipt.json").read_bytes())
    profile = output / "profile"
    frames, arrays = {}, {}
    def picture(screenshot, name):
        path = screenshot(name+".png")
        frames[name] = digest(path)
        with Image.open(path) as image:
            arrays[name] = np.asarray(image.convert("RGB"))[170:355,273:580].copy()
    with playing(player, project, resources, profile, output/"expired") as (click, _, _, _):
        click("ambient-toggle")
        expect_hidden(click, "sweets-window")
        assert slot(profile,"room-windows") is None
    grant = [1, [receipt["rule"]["scenario"]], [], []]
    save(profile,project,"room-unlocks",grant)
    with playing(player, project, resources, profile, output/"switch") as (click, _, _, shot):
        click("ambient-toggle")
        picture(shot,"off")
        click("sweets-window")
        assert slot(profile,"room-windows") == [1,[["ValentineSweets",True]]]
        picture(shot,"on")
        time.sleep(1.5)
        picture(shot,"motion")
    with playing(player, project, resources, profile, output/"reopened") as (click, _, _, shot):
        click("ambient-toggle")
        picture(shot,"restored")
        click("sweets-window")
        assert slot(profile,"room-windows") == [1,[["ValentineSweets",False]]]
        picture(shot,"off-again")
    counts = {name:int(np.any(arrays[name] != arrays["off"],axis=2).sum()) for name in ("on","motion","restored","off-again")}
    moving = int(np.any(arrays["motion"] != arrays["on"],axis=2).sum())
    assert min(counts[k] for k in ("on","motion","restored")) > counts["off-again"] + 15 and moving > 10, (counts,moving)
    assert slot(profile,"room-unlocks") == grant
    report = dict(case=22, sourceSceneSHA256=receipt["sceneSHA256"],sourceScenario=grant[1][0],
                  renderers=len(receipt["renderers"]), meshGuids=sorted({m for r in receipt["renderers"] for m in r["meshes"]}),
                  playerSHA256=digest(player),assemblySHA256=digest(room/"sweets-window-receipt.json"),
                  frames=frames, windowChangedPixels=counts, movementPixels=moving, coldReopen=True)
    (output/"verification.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for field in ("player","resources","room","output"):
        parser.add_argument("--"+field,type=Path,required=True)
    verify(**vars(parser.parse_args()))
