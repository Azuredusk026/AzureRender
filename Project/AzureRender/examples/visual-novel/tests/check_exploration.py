"""Replay screen coordinates on the real Player. No action IDs are injected."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import numpy as np
from PIL import Image

from test_replay import Replay, SAMPLE, gpu_passes, read, sha, write


def run(executable, output, project, package, width, height, created):
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise FileExistsError(f"Expected an empty evidence directory: {output}")
    if package:
        base = executable.parent
        descriptor = read(base/"game-launch.json")
        project = base/descriptor["project"]
        capture_dir = base/descriptor["resources"]/"captures"
        player = base/descriptor["player"]
        cmd = [executable, "--no-error-dialog"]
    else:
        project = project.resolve()
        shutil.copyfile(project, output/project.name)
        for folder in ("assets", "config"):
            shutil.copytree(project.parent/folder, output/folder,
                            ignore=shutil.ignore_patterns("*.azmeta", ".azure"))
        project = output/project.name
        player = executable
        capture_dir = output/"captures"
        cmd = [executable, "--project", project, "--resource-root", output]
    inputs = {path: sha(path) for path in [project, *(project.parent/"assets").rglob("*")]
              if path.is_file() and path.suffix != ".azmeta"}
    story = read(project.parent/"assets/story.azluadata")["value"]
    regions = {r["id"]: r for r in story["hotspots"]}
    first = regions[created or "inspect-beacon"]
    assert first["node"] == "quiet" and first["source"] == "pan"
    assert first.get("layer") == "beacon"
    scale = max(width/640, height/360)

    def project_rect(row, camera):
        x, y, w, h = row["rect"]
        return [width/2 + (x - camera - 320)*scale, height/2 + (y-180)*scale, w*scale, h*scale]

    def center(rect):
        x, y, w, h = rect
        return round(x+w/2), round(y+h/2)

    def inside(rect, point):
        x, y, w, h = rect
        return x <= point[0] < x+w and y <= point[1] < y+h

    replay = Replay()
    requests = []

    def pointer(frame, pos, owned, down):
        assert 0 <= pos[0] < width and 0 <= pos[1] < height, pos
        requests.append(dict(x=pos[0], y=pos[1], down=down, owned=owned))
        replay.at(frame, dict(op="input", domain="game-ui",
                              event=dict(action="pointer", x=pos[0], y=pos[1], down=down)))

    def click(frame, pos, owned=True):
        pointer(frame, pos, owned, True)
        pointer(frame+1, pos, owned, False)

    second = regions["light-beacon"]
    hit = center(project_rect(first, 80))
    again = center(project_rect(second, 80))
    miss = center(project_rect(first, 0))
    if created:
        assert not inside(project_rect(regions["inspect-beacon"], 80), hit)
        miss = (width//5, height//3)
    assert not inside(project_rect(first, 80), miss)
    # Screen coordinates in a moving pan. The first miss would have hit the
    # lamp at its original location, before the camera moved 80 canvas pixels.
    replay.shot(5, "probe-moving")
    replay.shot(34, "probe-ready")
    click(37, miss, False)
    replay.shot(40, "probe-miss")
    pointer(43, hit, True, True)
    pointer(45, miss, False, False)
    replay.shot(47, "probe-cancel")
    pointer(50, hit, True, True)
    replay.shot(52, "probe-held")
    pointer(55, hit, True, False)
    replay.shot(58, "probe-click")
    replay.shot(88, "probe-quiet")
    click(91, (140, height-18))  # Save the intermediate numeric state.
    click(95, (43, height-18))   # Next line returns to the platform.
    replay.shot(130, "probe-second")
    pointer(133, again, True, True)
    replay.shot(135, "probe-held-again")
    pointer(138, again, True, False)
    replay.shot(148, "probe-dissolve")
    replay.shot(171, "probe-lit")
    labels = [step["label"] for step in replay.steps if step["op"] == "screenshot"]
    replay.at(replay.frame, dict(op="assert", name="engine.screenshots", equals=len(labels)))
    write(output/"steps.json", dict(schemaVersion=1, steps=replay.steps))
    cmd.extend(["--save-root", output/"profile", "--width", str(width), "--height", str(height),
                "--game-ui-scale", "1", "--fixed-frame-step", "--capture-fps", "30", "--smoke-frames", "1",
                "--runtime-report", output/"runtime.json", "--validation-script", output/"steps.json",
                "--validation-report", output/"validation.json", "--gpu-pass-timing",
                "--gpu-timing-output", output/"timing.json"])
    write(output/"command.json", list(map(str, cmd)))
    if package and any((capture_dir/(label+".png")).exists() for label in labels):
        raise FileExistsError("Preserve existing game captures")
    startup = None
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
    with (output/"host.log").open("wb") as log:
        result = subprocess.run(cmd, cwd=output, stdout=log, stderr=subprocess.STDOUT, timeout=100,
                                startupinfo=startup, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    captures = output/"captures"
    if package:
        captures.mkdir(exist_ok=True)
        for label in labels:
            filename = label + ".png"
            if (capture_dir/filename).is_file() and not (captures/filename).exists():
                shutil.move(capture_dir/filename, captures/filename)
        # The launcher redirects the child to its own log in the package root.
        shutil.copyfile(base/"captures/game-startup.log", output/"player.log")
    log = (output/("player.log" if package else "host.log")).read_text(encoding="utf-8", errors="replace")
    assert not result.returncode and not any(s in log for s in (
        "Validation Error", "VUID-", "[error]", "[warning][script]")), log[-2500:]
    assert "Allocator after unload: buffers=0 images=0" in log, log[-1400:]
    assert not package or "Validation layer: disabled" in log, log[:700]
    assert all(sha(path) == digest for path, digest in inputs.items())
    runtime, receipt = read(output/"runtime.json"), read(output/"validation.json")
    assert "editorWorkspace" not in runtime and runtime["activeScripts"] == 1
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"] and runtime["uiDrawCalls"] > 0
    assert runtime["audioStarts"] >= 2
    assert receipt["passed"] and len(receipt["steps"]) == len(replay.steps), receipt["steps"][-2:]
    clicks, samples, images = [], {}, {}
    for i, (step, observed) in enumerate(zip(replay.steps, receipt["steps"])):
        if step["op"] == "input":
            clicks.append({k:observed["value"][k] for k in ("x", "y", "down", "owned")})
        if step["op"] == "screenshot":
            label = step["label"]
            assert observed["value"]["scheduled"] and observed["value"]["label"] == label
            samples[label] = json.loads(receipt["steps"][i+1]["value"])
            images[label] = np.asarray(Image.open(captures/(label+".png")).convert("RGB"), dtype=np.float32)
            assert images[label].shape == (height, width, 3)
    write(output/"samples.json", samples)
    assert clicks == requests, (clicks, requests)
    for label, row in (("probe-moving", first), ("probe-ready", first), ("probe-miss", first),
                       ("probe-cancel", first), ("probe-held", first),
                       ("probe-second", second), ("probe-held-again", second)):
        frame = samples[label]
        visible = {v["id"]: v for v in frame["regions"]}
        active = visible[row["id"]]
        assert active["rect"] == row["rect"] and active["layer"] == "beacon"
        expected = project_rect(row, frame["camera"][0])
        assert max(abs(x-y) for x,y in zip(active["bounds"], expected)) < 1.6, (label, active, expected)
        if row is second:
            assert "inspect-beacon" not in visible and first["id"] not in visible
        else:
            assert "light-beacon" not in visible
    # RmlUi must display the pressed style without firing until release.
    def pressed_delta(a, b, point):
        x, y = point
        difference = images[a][y-9:y+9,x-9:x+9] - images[b][y-9:y+9,x-9:x+9]
        return float(np.abs(difference).mean())
    press = [pressed_delta("probe-cancel", "probe-held", hit),
             pressed_delta("probe-second", "probe-held-again", again)]
    assert min(press) > 3, press
    assert samples["probe-moving"]["camera"][0] < 20
    assert samples["probe-ready"]["camera"][0] == 80
    assert all(not samples["probe-"+s]["regions"] for s in ("click", "quiet", "dissolve", "lit"))
    assert samples["probe-lit"]["camera"][0] == -16
    assert 0 < samples["probe-dissolve"]["transition"]["progress"] < 1
    states = []
    for suffix, node, n, lit in (("", "quiet", 1, False), ("-auto", "signal", 2, True)):
        (save,) = (output/"profile").glob("*/save-"+story["saveSlot"]+suffix+".json")
        data = read(save)["payload"]
        assert data[3] == node and data[8] == "pan" and dict(data[7]) == {"clues":n,"lit":lit}, data
        states.append(dict(node=data[3], variables=dict(data[7]), fromNode=data[8]))
    # Check a fixed patch on the physical bulb in scene coordinates. The
    # camera and the projected lamp position differ between the two nodes.
    def brightness(name):
        camera = samples[name]["camera"][0]
        x, y = round(width/2 + (574-camera-320)*scale), round(height/2 + (125-180)*scale)
        assert 5 <= x < width-5 and 5 <= y < height-5
        return float(images[name][y-5:y+5, x-5:x+5].mean())
    bulb = {name:brightness(name) for name in ("probe-ready", "probe-quiet", "probe-lit")}
    assert bulb["probe-lit"] > max(bulb["probe-ready"], bulb["probe-quiet"])+40, bulb
    diff = float(np.abs(images["probe-quiet"]-images["probe-lit"]).mean())
    assert diff > 5, diff
    timing = read(output/"timing.json")
    assert timing["samples"] >= 171 and f"Rendered frames: {timing['samples']}" in log
    summary = dict(entry=executable.name, playerSha256=sha(player), entrySha256=sha(executable),
                   project=str(project), resolution=[width,height], device=timing["gpu"],
                   frames=timing["samples"], fixedSteps=runtime["fixedSteps"], liveBuffers=0, liveImages=0,
                   audioStarts=runtime["audioStarts"], pointerEvents=clicks, states=states, bulb=bulb, pressedDelta=press,
                   actualBounds={k: s["regions"] for k,s in samples.items()}, difference=diff,
                   steps=receipt["completedSteps"], scriptErrors=runtime["scriptErrors"],
                   presentationErrors=runtime["presentationErrors"], unchanged=True, gpu=gpu_passes(output))
    write(output/"summary.json", summary)
    print(json.dumps(summary, ensure_ascii=False))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=SAMPLE/"project.azureproject")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--width", type=int, default=960)
    parser.add_argument("--height", type=int, default=540)
    parser.add_argument("--package", action="store_true")
    parser.add_argument("--created")
    a = parser.parse_args()
    if a.output:
        run(a.executable.resolve(), a.output.resolve(), a.project, a.package, a.width, a.height, a.created)
    elif a.package:
        parser.error("Choose a managed --output to keep the packaged game's captures and reports")
    else:
        with tempfile.TemporaryDirectory(prefix="azure-exploration-") as folder:
            run(a.executable.resolve(), Path(folder), a.project, False, a.width, a.height, a.created)
