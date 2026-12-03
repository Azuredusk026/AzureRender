"""Compare the authored window light on and off through the production Player."""

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess

from PIL import Image


ENGINE = Path(__file__).resolve().parents[2]
EXAMPLE = ENGINE / "examples" / "window-light"
SIZE = (320, 160)
FRAMES = 10
# Both rectangles are on the back wall and within the spot cone.
INSIDE_BOX = (172, 48, 185, 62)
OUTSIDE_BOX = (236, 48, 249, 62)


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def capture(player, root, level, name):
    folder = root / name
    folder.mkdir()
    project = root / "project" / "project.azureproject"
    write_json(project.with_name("exhibit.azurelevel"), level)
    frames = folder / "frames"
    command = [
        str(player), "--project", str(project),
        "--width", str(SIZE[0]), "--height", str(SIZE[1]),
        "--qa-camera", "scene", "--qa-light", "scene", "--fixed-frame-step",
        "--capture-dir", str(frames), "--capture-frames", str(FRAMES),
        "--capture-fps", "30", "--runtime-report", str(folder / "runtime.json"),
    ]
    write_json(folder / "command.json", command)
    with (folder / "player.log").open("w", encoding="utf-8") as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, cwd=root, timeout=70, check=True)
    log = (folder / "player.log").read_text(encoding="utf-8", errors="replace")
    if re.search(r"VUID-|Validation Error|\[error\]", log):
        raise AssertionError(f"{name}: Player reported a validation error")
    if "Allocator after unload: buffers=0 images=0" not in log:
        raise AssertionError(f"{name}: Player did not confirm clean resource release")
    runtime = json.loads((folder / "runtime.json").read_text(encoding="utf-8"))
    if runtime["scriptErrors"] or runtime["presentationErrors"]:
        raise AssertionError(f"{name}: Player reported runtime errors")
    paths = sorted(frames.glob("frame_*.png"))
    if len(paths) != FRAMES:
        raise AssertionError(f"{name}: expected {FRAMES} frames, received {len(paths)}")
    return paths


def measure(off_path, on_path):
    with Image.open(off_path) as off_image, Image.open(on_path) as on_image:
        if off_image.size != SIZE or on_image.size != SIZE:
            raise AssertionError(f"Expected {SIZE} captures, received {off_image.size} and {on_image.size}")
        off = off_image.convert("L")
        on = on_image.convert("L")
        near = [new - old for old, new in zip(off.crop(INSIDE_BOX).tobytes(), on.crop(INSIDE_BOX).tobytes())]
        far = [abs(new - old) for old, new in zip(off.crop(OUTSIDE_BOX).tobytes(), on.crop(OUTSIDE_BOX).tobytes())]
    return {"insideMedianIncrease": median(near), "outsideMaxDifference": max(far)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    player = args.player.resolve(strict=True)
    root = args.output.resolve()
    root.mkdir()
    (root / "project").mkdir()
    shutil.copyfile(EXAMPLE / "project.azureproject", root / "project" / "project.azureproject")
    source = (EXAMPLE / "exhibit.azurelevel").read_bytes()
    level = json.loads(source)
    dark_level = deepcopy(level)
    dark_level["lights"][0]["enabled"] = False
    off = capture(player, root, dark_level, "off")
    on = capture(player, root, level, "on")
    deltas = [measure(off_path, on_path) for off_path, on_path in zip(off, on)]
    result = {
        "playerSHA256": hashlib.sha256(player.read_bytes()).hexdigest(),
        "levelSHA256": hashlib.sha256(source).hexdigest(),
        "frameSize": SIZE,
        "framesPerCase": FRAMES,
        "insideBoxPixels": INSIDE_BOX,
        "outsideBoxPixels": OUTSIDE_BOX,
        "minInsideMedianIncrease": min(frame["insideMedianIncrease"] for frame in deltas),
        "maxOutsideDifference": max(frame["outsideMaxDifference"] for frame in deltas),
        "cleanAllocatorExits": 2,
    }
    write_json(root / "measurements.json", result)
    if result["minInsideMedianIncrease"] < 8 or result["maxOutsideDifference"] > 1:
        raise AssertionError(f"Window fill outside the accepted luminance range: {result}")
    print(json.dumps(result))


if __name__ == "__main__":
    main()
