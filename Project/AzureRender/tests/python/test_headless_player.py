"""Compare the windowed and offscreen Player on the same deterministic project."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops


def check_graph(path):
    graph = json.loads(path.read_text(encoding="utf-8"))
    assert graph["schemaVersion"] == 2 and graph["submission"] == 1 and graph["realized"]
    assert isinstance(graph["groups"], list)
    assert all(e["sync"] in ("externalBarrier", "subpassDependency", "localReadByRegion") for e in graph["edges"])
    passes, resources = graph["passes"], graph["resources"]
    order = graph["executionOrder"]
    assert order and len(order) == len(set(order))
    assert all(passes[p]["position"] == pos for pos, p in enumerate(order))
    assert all(p["id"] == i and (i in order) == (p["position"] is not None)
               for i, p in enumerate(passes))
    assert all(r["id"] == i for i, r in enumerate(resources))
    for p in passes:
        for use in p["uses"]:
            assert use["resource"] in p["writes" if use["write"] else "reads"]
            resource = resources[use["resource"]]
            if p["position"] is not None:
                assert resource["firstUse"] <= p["position"] <= resource["lastUse"]
    assert graph["edges"] and graph["barriers"]
    for edge in graph["edges"]:
        src, dst = passes[edge["from"]], passes[edge["to"]]
        if src["position"] is not None and dst["position"] is not None:
            assert src["position"] < dst["position"]
    for barrier in graph["barriers"]:
        assert barrier["pass"] is None or barrier["pass"] in order
        assert resources[barrier["resource"]]["kind"] in {"image", "buffer"}


def capture(player, project, output, headless):
    output.mkdir()
    timing = output / "timing.json"
    runtime = output / "runtime.json"
    command = [str(player), "--project", str(project), "--width", "960", "--height", "540", "--game-ui-scale", "1",
               "--capture-dir", str(output / "frames"), "--capture-frames", "4", "--capture-fps", "30",
               "--gpu-pass-timing", "--gpu-timing-output", str(timing), "--runtime-report", str(runtime)]
    if headless:
        command.extend(["--headless", "--render-graph-output", str(output / "视图 graph.json")])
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
    pacing = data["framePacing"]
    assert (pacing["presentMode"] == "OFFSCREEN") == headless
    # A capture sequence follows the configured rate even on an unfocused host.
    assert pacing["lastEffectiveRate"] == pacing["maximumRate"] and pacing["rateChanges"] == 0, pacing
    assert data["samples"] == data["submission"]["frames"] == 4
    assert data["gpuPassTimings"] and all(p["samples"] for p in data["gpuPassTimings"])
    assert not state["presentationErrors"] and not state["scriptErrors"]
    assert state["uiDrawCalls"] and state["animationFrames"]
    if headless:
        check_graph(output / "视图 graph.json")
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
