"""Check paired public transport fixtures, including motion, clipping and filtering."""

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image

from .indirect_light_fixture import level


def require(valid, message):
    if not valid:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def frame(path):
    with Image.open(path) as image:
        return np.array(image.convert("RGB"), dtype=np.int16)


def difference(current, control):
    require(current.shape == control.shape and current.ndim == 3 and current.shape[2] == 3,
            "Mismatched RGB images")
    signed = current.astype(np.int16) - control.astype(np.int16)
    energy = np.abs(signed).sum(axis=2)
    total = int(energy.sum())
    center = [None, None]
    if total:
        center = [float(np.dot(energy.sum(axis=1-i), np.arange(energy.shape[i])) / total)
                  for i in (1, 0)]
    return dict(deltaRgb=signed.mean((0, 1)).tolist(), center=center,
                pixels=int(np.count_nonzero(energy)), absolute=total,
                edge=sum(int(np.abs(np.diff(energy, axis=i)).max()) for i in (0, 1)))


def check_bounce(still, motion):
    require(len(motion) == 54, "Expected 54 light samples at 60 Hz")
    require(not still["blocked"]["absolute"] and not still["dark"]["absolute"],
            "Blocker and disabled light must both match disabled GI")
    r, g, b = still["on"]["deltaRgb"]
    require(r > 0 and r > 4 * max(g, b) and still["on"]["pixels"] > 0, "Missing red diffuse bounce")
    require(motion[0] == still["on"], "The moving light must begin at the static reference")
    energy = [sample["absolute"] for sample in motion]
    high = energy[0]
    for first, last, sign in ((12, 23, -1), (25, 35, 1), (37, 53, -1)):
        require(all((energy[i+1] - energy[i]) * sign >= 0 for i in range(first, last)),
                "Unexpected temporal response direction")
    require(.001 * high < energy[23] < .1 * high and energy[35] > .9 * high
            and energy[-1] < .01 * high, "Missing occlusion, recovery or lamp motion")


def check_mirror(still, motion):
    require(len(motion) == 54, "Expected 54 reflection samples at 60 Hz")
    require(not still["mirror-empty"]["absolute"] and not still["mirror-clipped"]["absolute"],
            "Mirror fallback or wrong-side clipping changed the control")
    main = still["mirror"]
    blurred = still["mirror-filtered"]
    require(main["absolute"] and main["deltaRgb"][0] > main["deltaRgb"][1], "Missing reflected source")
    require(blurred["pixels"] > main["pixels"] and 0 < blurred["edge"] < main["edge"],
            "Filter must broaden the projected footprint and soften its edge")
    require(still["mirror-moved"]["absolute"] and
            still["mirror-moved"]["center"][0] > main["center"][0], "Stationary reflected source")
    require(all(entry["absolute"] for entry in motion), "Moving source lost in the mirror")
    x = [sample["center"][0] for sample in motion]
    require(x[0] < main["center"][0] < x[-1] and x[0] == x[4] and x[-1] == x[45]
            and all(a <= b + .5 for a, b in zip(x, x[1:])), "Discontinuous reflected travel")


def check_selection(still, motion):
    require(len(motion) == 54, "Expected 54 camera samples at 60 Hz")
    require(still["mirror"]["absolute"] > 0 and still["mirror"] == still["mirror-tagged"],
            "A tagged source must retain its coverage")
    for name in ("mirror-range", "mirror-occluded", "mirror-untagged"):
        require(not still[name]["absolute"], "Unexpected radiance from " + name)
    require(all(sample["absolute"] > 0 for sample in motion), "Camera motion lost the mirror")
    x = [sample["center"][0] for sample in motion]
    require(x[0] > still["mirror"]["center"][0] > x[-1] and x[0] == x[4] and x[-1] == x[45] and
            all(a + .5 >= b for a, b in zip(x, x[1:])), "Reflected parallax")


def check_coverage(still):
    full, half = still["mirror"], still["mirror-fading"]
    require(still["mirror-hidden"]["absolute"] == 0, "Hidden instance cast a reflection")
    require(full["absolute"] > half["absolute"] > 0, "Ignored reflected node opacity")
    require(half == still["mirror-weighted"], "Inconsistent radiance and coverage")


def inspect(root, planar, selection=False, coverage=False):
    modes = (["mirror", "mirror-empty", "mirror-clipped", "mirror-filtered", "mirror-moved"]
             if planar else ["on", "blocked", "dark"])
    off = "mirror-off" if planar else "off"
    animated = "mirror-moving" if planar else "moving"
    if selection:
        require(planar, "Source selection requires a planar fixture")
        modes = ["mirror", "mirror-tagged", "mirror-untagged", "mirror-occluded", "mirror-range"]
        animated = "mirror-camera-moving"
    if coverage:
        require(planar and not selection, "Coverage requires a separate planar fixture")
        modes = ["mirror", "mirror-hidden", "mirror-fading", "mirror-weighted"]
        animated = "mirror"
    records = {}

    def samples(mode):
        folder = root if mode == animated else root.with_name(root.name + "-" + mode)
        images = sorted((folder / "frames").glob("frame_*.png"))
        count = 54 if mode.endswith("moving") else 1
        require([p.name for p in images] == [f"frame_{i:06}.png" for i in range(count)], "Capture sequence")
        manifest = json.loads((folder / "frames/capture_manifest.json").read_bytes())
        require(manifest["capturedFrames"] == count and manifest["fps"] == 60 and
                manifest["qaIsolation"] == ("beauty" if planar else "indirect-irradiance"), "Capture settings")
        runtime = json.loads((folder / "runtime.json").read_bytes())
        require(not runtime["presentationErrors"] and not runtime["scriptErrors"] and
                runtime["fixedSteps"] == count - 1 and
                runtime["activeScripts"] == ((1 if planar else 2) if count > 1 else 0), "Script state")
        log = (folder / "log.txt").read_text(encoding="utf-8", errors="replace")
        require("VUID-" not in log and "Allocator after unload: buffers=0 images=0" in log, "Resource lifetime")
        fixture = folder / "fixture.json"
        require(json.loads(fixture.read_bytes()) == json.loads(json.dumps(level(mode))), "Fixture mismatch")
        records[mode] = dict(scene=digest(fixture), runtime=digest(folder / "runtime.json"),
                             frames=hashlib.sha256("".join(map(digest, images)).encode()).hexdigest())
        return images

    control = frame(samples(off)[0])
    still = {mode: difference(frame(samples(mode)[0]), control) for mode in modes}
    if coverage:
        check_coverage(still)
        return dict(inputs=records, static=still, control=off, samples=1,
                    resolution=list(control.shape[:2][::-1]))
    if selection:
        motion = [difference(frame(shot), frame(base)) for shot, base in
                  zip(samples(animated), samples("mirror-camera-off-moving"), strict=True)]
        check_selection(still, motion)
    else:
        motion = [difference(frame(image), control) for image in samples(animated)]
        (check_mirror if planar else check_bounce)(still, motion)
    markers = (0, 6, 12, 18, 23, 30, 35, 46, 53)
    return dict(inputs=records, static=still, animated={str(i): motion[i] for i in markers},
                control=off, samples=len(motion), resolution=list(control.shape[:2][::-1]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("bounce", "mirror", "selection", "coverage"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    print(json.dumps(inspect(args.directory, args.kind != "bounce", args.kind == "selection", args.kind == "coverage"),
                     indent=2, allow_nan=False))
