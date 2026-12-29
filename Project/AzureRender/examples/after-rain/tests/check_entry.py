"""Verify a newly authored opening in the delivered Player with native window messages."""
import argparse
from pathlib import Path
import sys

from PIL import Image, ImageChops, ImageStat

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "visual-novel/tests"))
from test_replay import read, sha, write
from window_input import capture_player, package_inputs


def verify(package, creation, work):
    project_info = read(creation)
    edit = project_info["story"]
    assert project_info["passed"] and edit["undoRedo"]
    manifest = read(package / "game_manifest.json")
    assert project_info["projectId"] == manifest["projectId"]
    assert (package / manifest["entry"]).is_file()
    player, project, resources = package_inputs(package)
    owner = (project.parent / edit["path"]).resolve(strict=True)
    assert owner.is_relative_to(project.parent) and sha(owner) == edit["editedSha256"]
    assert all(sha(project.parent / name) == project_info["inputs"][name] for name in edit["unchangedTables"])
    assert sha(package / "GAME-GUIDE.md") == project_info["inputs"]["GAME-GUIDE.md"]
    story = read(project.parent / "assets/story.azluadata")["value"]
    assert edit["node"] == story["start"] and edit["text"] in [n["text"] for n in read(owner)["value"]["nodes"]
                                                             if n["id"] == story["start"]]
    assert not work.is_relative_to(package)
    work.mkdir(parents=True, exist_ok=False)
    # The authored template is 16:9. Use the public skin's screen coordinates
    # and the first grid card, without looking up widget identifiers.
    extent, count = (960, 540), 158
    clicks = [(18, 30, (171, 233)), (83, 96, (792, 422)), (119, 133, (210, 180))]
    messages = capture_player(player, project, resources, work, extent, count, clicks, packaged=True)
    assert len(messages) == len(clicks) * 2
    log = (work / "player.log").read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log
    assert not any(s in log for s in ("[error]", "Validation Error", "VUID-", "[warning][script]")), log[-1500:]
    runtime = read(work / "runtime.json")
    assert runtime["activeScripts"] == 1 and runtime["audioStarts"] >= 2 and runtime["uiDrawCalls"] > 0
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"]
    assert len(list((work / "raw").glob("frame_*.png"))) == count == read(work / "timing.json")["samples"]
    slot, = (work / "profile").glob("project-*/save-" + story["saveSlot"] + ".json")
    payload = read(slot)["payload"]
    assert payload[3] == edit["node"] and payload[13] == edit["text"], payload[3:5]
    assert payload[14].startswith("rgb1:") and len(payload[14]) == 82949
    assert sha(owner) == edit["editedSha256"]
    shots = dict(title=12, writing=41, opening=75, saving=111, restored=151)
    images = {}
    for label, i in shots.items():
        with Image.open(work / "raw" / f"frame_{i:06d}.png") as frame:
            assert frame.size == extent
            images[label] = frame.convert("RGB")
    area = (55, 434, 805, 474)
    delta = ImageChops.difference(images["writing"], images["opening"]).crop(area).convert("L")
    bright = sum(delta.histogram()[110:])
    assert bright > 90, ("No typewriter progression", bright)
    change = ImageStat.Stat(ImageChops.difference(images["saving"], images["opening"])).mean
    assert max(change) > 12, ("Missing save grid", change)
    result = dict(passed=True, player=sha(player), entry=manifest["entry"], projectId=manifest["projectId"],
                  editedTable=edit["path"], opening=payload[13], slot=sha(slot), frames=count,
                  physicalInput=False, validationScript=False, messages=messages, shots=shots, newTextPixels=bright)
    write(work / "summary.json", result)
    print("PASS", result["entry"], result["opening"], count, "frames", bright, "new text pixels")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--creation", type=Path, required=True, help="Project creation summary with an edited plain line")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    verify(args.package.resolve(strict=True), args.creation.resolve(strict=True), args.output.resolve())
