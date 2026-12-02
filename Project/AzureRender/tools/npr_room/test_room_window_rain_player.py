"""Check the live RoomScene window weather in the standalone Player."""

import argparse
from itertools import groupby
import json
import os
from pathlib import Path
from statistics import median

import numpy as np
from PIL import Image

from tools.bind_animation_actions import read_json
from tools.npr_room.pbr_materials import write
from tools.npr_room.test_notes_player import playing
from tools.npr_room.window_rain import RAIN, WEATHER_INPUT

# Fixed room camera: the left pane and its central mullion are clear of the moving chair.
PANE = np.s_[21:175, 275:590]
MULLION = np.s_[20:115, 601:627]


def inspect_frames(path, window_node):
    rows = [json.loads(line)["nodes"] for line in path.read_text(encoding="utf-8").splitlines()]
    presence = [(visible, sum(1 for _ in span)) for visible, span in groupby(RAIN in row for row in rows)]
    assert [visible for visible, _ in presence] == [False, True, False], presence
    active = [row for row in rows if RAIN in row]
    depth = min(row[RAIN]["worldBounds"]["min"][0] - row[window_node]["worldBounds"]["max"][0]
                for row in active)
    assert depth > .01, depth
    samples = [[joint["world"][13] for joint in row[RAIN]["joints"]] for row in active]
    steps = [current - prior for before, after in zip(samples, samples[1:])
             for prior, current in zip(before, after, strict=True)]
    falling = [step for step in steps if -.06 < step < -.0005]
    assert len(falling) >= 20 and len(falling) > len(steps) * .60, steps
    vertical_step = median(falling)
    assert -.025 < vertical_step < -.008, vertical_step
    return dict(visibility=presence, minimumDepthBehindFrame=depth, medianVerticalStep=vertical_step,
                descendingSamples=len(falling))


def compare(captures):
    colors = []
    for path in captures:
        with Image.open(path) as item:
            assert item.size == (1280, 720), item.size
            colors.append(np.asarray(item.convert("RGB"), dtype=np.int16))
    clear, first, second, restored = (color[PANE] for color in colors)

    def changed(left, right):
        return np.max(np.abs(left - right), axis=-1) > 6

    after_clear = changed(clear, restored)
    wet = [int(np.count_nonzero(changed(clear, sample) & ~after_clear)) for sample in (first, second)]
    motion = int(np.count_nonzero(changed(first, second) & ~after_clear))
    dry = int(np.count_nonzero(after_clear))
    assert min(wet) >= 120 and motion >= 80, (wet, motion, dry)
    assert dry <= max(30, int(min(wet) * .20)), (wet, dry)
    mullion = [int(np.count_nonzero(changed(colors[0][MULLION], color[MULLION]))) for color in colors[1:]]
    assert mullion == [0, 0, 0], mullion
    return dict(wetPixels=wet, movingPixels=motion, dryReturnChangedPixels=dry, mullionChangedPixels=mullion)


def replay(player, project, resources, output, window_node):
    descriptor = read_json(project)
    bindings = descriptor["runtime"]["input"]
    assert WEATHER_INPUT in bindings, "The project has no room rainfall control"
    key, = bindings[WEATHER_INPUT]
    output.mkdir(exist_ok=False)
    request = output / "pose-request.json"
    write(request, dict(frameLimit=1800, nodes=[dict(id=window_node), dict(id=RAIN, joints=list(range(8)))]))
    environment = "AZURE_RENDER_POSE_TRACE"
    previous = os.environ.get(environment)
    os.environ[environment] = str(request)
    channel = None

    def ready(window, call):
        nonlocal channel
        channel = call
        call("input", domain="game", event={"action": "focus", "focused": True})

    try:
        with playing(player, project, resources, output / "profile", output / "native",
                     level_reference="inspection:/room.azurelevel", on_ready=ready,
                     player_args=("--fixed-frame-step",)) as (_, press, _, shot):
            dry = shot("weather-clear.png")
            press(key, domain="game")
            first = shot("weather-rain-first.png")
            channel("wait-frames", frames=9)
            second = shot("weather-rain-second.png")
            press(key, domain="game")
            restored = shot("weather-restored.png")
    finally:
        if previous is None:
            del os.environ[environment]
        else:
            os.environ[environment] = previous

    proof = inspect_frames(output / "pose-frames.jsonl", window_node)
    proof.update(compare((dry, first, second, restored)))
    write(output / "verification.json", proof)
    print(json.dumps(proof))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "project", "resources", "output"):
        parser.add_argument("--" + name, type=lambda value: Path(value).resolve(), required=True)
    parser.add_argument("--window-frame", required=True)
    args = parser.parse_args()
    replay(args.player, args.project, args.resources, args.output, args.window_frame)
