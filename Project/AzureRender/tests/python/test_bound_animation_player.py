"""Run a self-authored vent, swivel and operator through the normal Player input."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
from pathlib import Path
import shutil
import subprocess

from fixtures.bound_animation import NODES, model, prepare
from project_data import digest, read, save
from test_prop_hinge_player import pixel_difference


FPS = 60
FRAMES = 142
INPUTS = ((8, 70), (23, 70), (82, 71))


def play(player, project, output):
    actions = output / "input.json"
    save(actions, dict(schemaVersion=1, actions=[dict(frame=frame + offset, action="key", key=key, down=not offset)
         for frame, key in INPUTS for offset in (0, 1)]))
    command = [player, "--project", project, "--game-actions", actions, "--runtime-report", output / "runtime.json",
               "--width", "640", "--height", "360", "--capture-dir", output / "frames", "--capture-fps", str(FPS),
               "--capture-frames", str(FRAMES), "--qa-camera", "full-body-front", "--qa-light", "stylized-key",
               "--qa-animation"]
    with (output / "player.log").open("wb") as log:
        subprocess.run(command, cwd=output, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=180)


def verify(output):
    runtime = read(output / "runtime.json")
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"], (
        runtime["scriptErrors"], runtime["presentationErrors"])
    assert runtime["replayedActions"] == 2 * len(INPUTS)
    frames = runtime["routeFrames"]
    captures = sorted((output / "frames").glob("frame_*.png"))
    assert len(frames) == len(captures) == FRAMES
    clocks = {node: [next(item for item in row["animations"] if item["node"] == node)
                     for row in frames] for node in NODES}
    actor = clocks["operator"]
    transitions = [index for index, (a, b) in enumerate(zip(actor, actor[1:]), 1) if a["clip"] != b["clip"]]
    assert [actor[index]["clip"] for index in transitions] == [1, 0, 2, 0], transitions
    opened, first_idle, closed, second_idle = transitions
    assert abs(frames[opened]["frame"] - INPUTS[0][0]) <= 2
    assert abs(frames[closed]["frame"] - INPUTS[2][0]) <= 2
    duplicate = next(index for index, frame in enumerate(frames) if frame["frame"] >= INPUTS[1][0])
    assert opened < duplicate < first_idle
    for start, end, duration in ((opened, first_idle, .8), (closed, second_idle, .65)):
        assert all(b["time"] > a["time"] for a, b in zip(actor[start:end], actor[start + 1:end]))
        assert duration - 1 / FPS - 1e-7 <= actor[end - 1]["time"] < duration
        assert actor[end]["time"] <= 1 / FPS and actor[end]["previousClip"] == actor[start]["clip"]
        assert actor[end]["blend"] < 1
    cue_frames = {}
    for node, settings in (("swivel", (.10, .10)), ("vent", (.20, .15))):
        for clip, cue, start, upper in zip((1, 2), settings, (opened, closed), (first_idle, second_idle), strict=True):
            index = next(i for i in range(start, upper) if clocks[node][i]["clip"] == clip)
            assert abs(actor[index]["time"] - cue) <= 1 / FPS + 1e-7, (node, cue, actor[index], clocks[node][index])
            indices = [i for i in range(start, upper) if clocks[node][i]["clip"] == clip]
            assert all(clocks[node][b]["time"] > clocks[node][a]["time"] for a, b in zip(indices, indices[1:]))
            cue_frames[f"{node}-{clip}"] = dict(frame=frames[index]["frame"], expectedActorSeconds=cue,
                                                actorSeconds=actor[index]["time"], targetSeconds=clocks[node][index]["time"])
    assert clocks["swivel"][first_idle]["clip"] == clocks["swivel"][second_idle]["clip"] == 0
    assert clocks["vent"][first_idle]["clip"] == 1 and clocks["vent"][second_idle]["clip"] == 2
    labels = dict(initial=opened - 1, moving=opened + 15, opened=first_idle + 9,
                  closing=closed + 14, closed=second_idle + 9)
    pixels = {name: pixel_difference(captures[labels["initial"]], captures[index]) for name, index in labels.items()}
    assert min(pixels["moving"], pixels["opened"], pixels["closing"]) > 100, pixels
    assert pixels["closed"] <= 100, pixels
    for name, index in labels.items():
        shutil.copyfile(captures[index], output / f"{name}.png")
    repeated = [dict(frame=frames[index]["frame"], **{node: clocks[node][index]["time"] for node in NODES})
                for index in (duplicate - 1, duplicate, duplicate + 1)]
    return dict(frames=len(frames), actorTransitions=[dict(frame=frames[index]["frame"], **actor[index])
                for index in transitions], repeatedInput=repeated, cues=cue_frames, changedPixels=pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output, player = args.output.resolve(), args.player.resolve()
    output.mkdir()
    project = prepare(output)
    play(player, project, output)
    summary = dict(playerSHA256=digest(player), **verify(output))
    save(output / "summary.json", summary)
    print(summary)


if __name__ == "__main__":
    main()
