"""Record a portable transport suite in one isolated, externally scheduled GPU job."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import time

from .indirect_light_fixture import create, level

SUITES = {
    "coverage": ("mirror", "mirror-off", "mirror-hidden", "mirror-fading", "mirror-weighted"),
    "bounce": ("moving", "on", "off", "blocked", "dark"),
    "mirror": ("mirror-moving", "mirror", "mirror-off", "mirror-empty", "mirror-clipped",
               "mirror-filtered", "mirror-moved"),
    "selection": ("mirror-camera-moving", "mirror-camera-off-moving", "mirror-tagged",
                  "mirror-untagged", "mirror-occluded", "mirror-range", "mirror", "mirror-off"),
}


def command(player, resources, project, folder, mode):
    result = [str(player), "--project", str(project / "test.azureproject"), "--resource-root", str(resources),
              "--save-root", str(project / "profile"), "--width", "768", "--height", "432", "--headless",
              "--fixed-frame-step", "--capture-fps", "60", "--disable-parallel-recording",
              "--runtime-report", str(folder / "runtime.json"), "--qa-camera", "scene", "--qa-light", "scene",
              "--capture-dir", str(folder / "frames"), "--capture-frames", "54" if mode.endswith("moving") else "1"]
    if not mode.startswith("mirror"):
        result.extend(["--qa-isolation", "indirect-irradiance"])
    return result


def capture(player, resources, root, kind, timeout):
    cutoff = time.monotonic() + timeout
    if not player.is_file() or not (resources / "shaders").is_dir():
        raise ValueError("Expected a matching player and resource root")
    if not 0 < timeout <= 130:
        raise ValueError("Expected a positive job timeout up to 130 seconds")
    project = root.with_name(root.name + "-project")
    targets = [(mode, root if not i else root.with_name(root.name + "-" + mode))
               for i, mode in enumerate(SUITES[kind])]
    if project.exists() or any(folder.exists() for _, folder in targets):
        raise FileExistsError("Use a new suite prefix")
    create(project)
    env = dict(os.environ, AZURERENDER_RESOURCE_ROOT=str(player.parent),
               PATH=str(player.parent) + os.pathsep + os.environ.get("PATH", ""))
    for mode, folder in targets:
        folder.mkdir()
        scene = json.dumps(level(mode), indent=2, allow_nan=False) + "\n"
        (project / "assets/scene.azurelevel").write_text(scene, encoding="utf-8")
        (folder / "fixture.json").write_text(scene, encoding="utf-8")
        args = command(player, resources, project, folder, mode)
        (folder / "cmd.json").write_text(json.dumps(args, indent=2) + "\n", encoding="utf-8")
        remaining = cutoff - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("Transport capture deadline")
        with (folder / "log.txt").open("xb") as log:
            subprocess.run(args, cwd=folder, env=dict(env, TEMP=str(folder), TMP=str(folder)), stdout=log,
                           stderr=subprocess.STDOUT, check=True, timeout=remaining)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("suite", choices=SUITES)
    parser.add_argument("player", type=Path)
    parser.add_argument("resources", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--timeout", type=float, default=125.)
    args = parser.parse_args()
    capture(args.player.resolve(), args.resources.resolve(), args.directory.resolve(), args.suite, args.timeout)
