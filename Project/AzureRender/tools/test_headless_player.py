"""Compare the windowed and offscreen Player on the same deterministic project."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops


def capture(player, project, output, headless):
    output.mkdir()
    timing = output / "timing.json"
    runtime = output / "runtime.json"
    command = [str(player), "--project", str(project), "--width", "960", "--height", "540", "--game-ui-scale", "1",
               "--capture-dir", str(output / "frames"), "--capture-frames", "4", "--capture-fps", "30",
               "--gpu-pass-timing", "--gpu-timing-output", str(timing), "--runtime-report", str(runtime)]
    if headless:
        command.append("--headless")
    env = dict(os.environ, AZURERENDER_EDITOR_CONFIG=str(output / "settings"))
    result = subprocess.run(command, cwd=output, env=env, capture_output=True, text=True,
                            encoding="utf-8", errors="replace", timeout=120)
    log = result.stdout + result.stderr
    if result.returncode or "VUID-" in log or "Validation Error" in log:
        raise RuntimeError(log)
    if "Allocator after unload: buffers=0 images=0" not in log:
        raise RuntimeError("Missing clean GPU shutdown in " + str(output))
    data = json.loads(timing.read_text(encoding="utf-8"))
    state = json.loads(runtime.read_text(encoding="utf-8"))
    assert (data["framePacing"]["presentMode"] == "OFFSCREEN") == headless
    assert data["samples"] == data["submission"]["frames"] == 4
    assert data["gpuPassTimings"] and all(p["samples"] for p in data["gpuPassTimings"])
    assert not state["presentationErrors"] and not state["scriptErrors"]
    assert state["uiDrawCalls"] and state["animationFrames"]
    images = sorted((output / "frames").glob("frame_*.png"))
    assert len(images) == 4
    return images


def main():
    player, source, output = (Path(arg).resolve() for arg in sys.argv[1:])
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as temporary:
        root = Path(temporary)
        project = root / "game"
        shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure"))
        inputs = (player.resolve(), project / "project.azureproject")
        window = capture(*inputs, root / "window", False)
        offscreen = capture(*inputs, root / "offscreen", True)
        for reference, candidate in zip(window, offscreen):
            with Image.open(reference) as left, Image.open(candidate) as right:
                assert left.size == right.size
                assert ImageChops.difference(left.convert("RGB"), right.convert("RGB")).getbbox() is None


if __name__ == "__main__":
    main()
