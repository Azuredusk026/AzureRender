"""Compare the normal room toolbar with the three Recovery PC reference frames."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image
from reference_inventory import digest
from test_notes_player import playing


def region(path, center, height):
    with Image.open(path) as image:
        if image.size[1] != height:
            raise AssertionError(image.size)
        half = round(26 * height / 1080)
        x, y = center
        return np.asarray(image.convert("L").crop((x-half, y-half, x+half, y+half)), dtype=float)


def compare(source, target, width, height, center_y):
    center = (round(width - 71 * height / 1080), round(center_y * height / 1080))
    reference = region(source, center, height)
    matches = []
    for dx in range(-2, 3):
        for dy in range(-2, 3):
            sample = region(target, (center[0] + dx, center[1] + dy), height)
            if sample.std() > 0:
                score = np.corrcoef(sample.ravel(), reference.ravel())[0, 1]
                matches.append((float(score), dx, dy))
    score, dx, dy = max(matches)
    assert score >= .90, (source, target, center, score)
    return {"center": center, "offsetPixels": [dx, dy], "correlation": round(score, 4)}


def compare_retail(reference, player_frame):
    # Windows recorded the 1280x720 retail client inside a 150%-DPI window.
    with Image.open(reference) as im:
        assert im.size == (856, 511)
        client = im.convert("L").crop((1, 30, 854, 510))
    with Image.open(player_frame) as im:
        assert im.size == (1280, 720)
        player = im.convert("L").resize(client.size, Image.Resampling.LANCZOS)
    measurements = {}
    for tool, y in (("notes", 301), ("todo", 361)):
        x, cy = round(1233 * client.width / 1280), round(y * client.height / 720)
        x0, y0, x1, y1 = x - 11, cy - 11, x + 11, cy + 11
        original = np.asarray(client.crop((x0, y0, x1, y1))).ravel()
        matches = []
        for dx in range(-2, 3):
            for dy in range(-2, 3):
                sample = np.asarray(player.crop((x0+dx, y0+dy, x1+dx, y1+dy))).ravel()
                matches.append((np.corrcoef(original, sample)[0, 1], dx, dy))
        score, dx, dy = max(matches)
        measurements[tool] = {"correlation": round(float(score), 4), "offsetInCapture": [dx, dy]}
    return {"reference": reference.name, "sha256": digest(reference), "clientCrop": [1, 30, 854, 510],
            "playerFrameSHA256": digest(player_frame), "controls": measurements}


def verify(player, resources, room, references, output, retail=None):
    output.mkdir()
    results = {}
    for width, height in ((1280, 720), (1280, 800), (1920, 1080)):
        name = f"{width}x{height}"
        with playing(player, room / "project.azureproject", resources, output / (name + "-profile"),
                     output / name, player_args=["--width", str(width), "--height", str(height)]) as (click, _, _, capture):
            first = capture("room.png")
            with Image.open(first) as im:
                assert im.size == (width, height), im.size
            reference = references / (name + ".png")
            scores = {}
            for tool, y, field in (("notes", 451, "note-title"), ("todo", 542, "todo-list-title")):
                scores[tool] = compare(reference, first, width, height, y)
                click(tool + "-toggle")
                # Moving focus into the panel distinguishes the open icon from hover.
                click(field)
                opened = capture(tool + "-open.png")
                center = scores[tool]["center"]
                delta = np.mean(np.abs(region(first, center, height) - region(opened, center, height)))
                assert delta > 6, (name, tool, delta)
                scores[tool]["activeMeanLumaDifference"] = round(float(delta), 3)
                click(tool + "-toggle")
            results[name] = {"referenceSHA256": digest(reference), "roomSHA256": digest(first), "controls": scores}
    result = {"playerSHA256": digest(player), "documentSHA256": digest(room / "assets/timer.rml"),
              "states": results}
    if retail is not None:
        result["retail"] = compare_retail(retail, output / "1280x720/room.png")
    (output / "tool-icon-replay.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("player", "resources", "room", "references", "output"):
        parser.add_argument("--" + field, type=Path, required=True)
    parser.add_argument("--retail", type=Path, help="Original shipped day-room capture at 150% Windows scaling")
    args = parser.parse_args()
    print(json.dumps(verify(args.player, args.resources, args.room, args.references, args.output, args.retail)))
