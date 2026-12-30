"""固定相机下分别验证毛发采光、全景背景、零模糊和环境切换。"""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops, ImageStat

from replay_plan import script


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "projects/ember-grove"


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")


def prepare(root):
    # This swatch has one independent groom and no scripts or UI. Keep the
    # authored camera and remove the opaque stage so it cannot cover the sky.
    project = root / "project.azureproject"
    shutil.copyfile(SOURCE / "swatch.azureproject", project)
    assets = root / "assets"
    assets.mkdir()
    for name in ("swatch.glb", "swatch.glb.azmeta", "swatch.azurelevel.azmeta"):
        shutil.copyfile(SOURCE / "assets" / name, assets / name)
    level = json.loads((SOURCE / "assets/swatch.azurelevel").read_bytes())
    for field in ("nodes", "resources"):
        level[field] = [entry for entry in level[field] if entry["id"] != "stage"]
    level["renderSettings"].update(skyMode=1, skyRotation=20, antiAliasing=0, bloomEnabled=False)
    write(root / "script.json", script({8: "sample"}, {}, 640, 360))
    return project, level


def render(project, level, name, strength=1, light="pine_attic", exposure=-1, blur=0, opacity=1):
    folder = project.parent / name
    folder.mkdir()
    world = dict(schemaVersion=1, studioLight=light, backgroundBlur=blur,
                 backgroundExposure=exposure, backgroundOpacity=opacity)
    level["renderSettings"].update(skyIntensity=strength, worldEnvironment=world)
    write(project.parent / "assets/swatch.azurelevel", level)
    result = subprocess.run([
        sys.argv[1], "--project", project, "--headless", "--resource-root", folder, "--save-root", folder / "save",
        "--width", "640", "--height", "360", "--fixed-frame-step", "--capture-fps", "60", "--smoke-frames", "12",
        "--qa-camera", "scene", "--qa-light", "scene", "--validation-script", project.parent / "script.json",
        "--validation-report", folder / "checks.json", "--runtime-report", folder / "runtime.json"],
        cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=55)
    log = result.stdout.decode("utf-8", "replace")
    if (result.returncode or "VUID-" in log or "Validation Error" in log or
            "Allocator after unload: buffers=0 images=0" not in log):
        raise RuntimeError(name + "\n" + log[-2000:])
    runtime = json.loads((folder / "runtime.json").read_bytes())
    if (runtime["scriptErrors"] or runtime["presentationErrors"] or
            not json.loads((folder / "checks.json").read_bytes())["passed"]):
        raise RuntimeError(name + " failed to present swatch")
    with Image.open(folder / "captures/sample.png") as image:
        return image.convert("RGB")


def delta(first, second):
    return sum(ImageStat.Stat(ImageChops.difference(first, second)).mean) / 3


def edge(image):
    return delta(image.crop((1, 0, image.width, image.height)),
                 image.crop((0, 0, image.width-1, image.height)))


def check(root):
    project, level = prepare(root)
    sharp = render(project, level, "sharp")
    dark = render(project, level, "dark", strength=0)
    lit = render(project, level, "lit", strength=2)
    soft = render(project, level, "soft", blur=.70)
    hidden = render(project, level, "hidden", opacity=0)
    changed = render(project, level, "changed", light="forest_slope")
    exposed = render(project, level, "exposed", exposure=1)
    background = (8, 8, 122, 352)
    coat = (294, 146, 346, 214)
    for label, frame, min_back, max_back, min_coat, max_coat in [
            ("light", (dark, lit), 0, .15, 1, 255),
            ("blur", (sharp, soft), 1, 255, 0, .25),
            ("opacity", (sharp, hidden), 2, 255, 0, .25),
            ("exposure", (sharp, exposed), 1, 255, 0, .25),
            ("selection", (sharp, changed), 2, 255, .2, 255)]:
        back = delta(*(f.crop(background) for f in frame))
        center = delta(*(f.crop(coat) for f in frame))
        print(label, "background / coat mean absolute differences", back, center)
        if not min_back <= back <= max_back or not min_coat <= center <= max_coat:
            raise RuntimeError(label + " affected the wrong surface")
    a, b, c = (edge(f.crop(background)) for f in (sharp, soft, hidden))
    print("Background horizontal detail (LOD 0 / 70% blur / 0% opacity)", a, b, c)
    if a <= 1.25*b or a < .4 or c > .15:
        raise RuntimeError("Panorama detail or opacity mismatch")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="studio-world-") as tmp:
        check(Path(tmp))
