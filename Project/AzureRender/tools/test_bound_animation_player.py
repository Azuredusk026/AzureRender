"""Run a self-authored vent, swivel and operator through the normal Player input."""

import argparse
import base64
from pathlib import Path
import shutil
import struct
import subprocess

from bind_animation_actions import write_bindings
from test_editor_story_choice import digest, read, save
from test_prop_hinge_player import TEMPLATE, component, make_asset, pixel_difference, quaternion


FPS = 60
FRAMES = 142
INPUTS = ((8, 70), (23, 70), (82, 71))
NODES = ("operator", "swivel", "vent")


def model(cube, path, start, opening, closing, poses):
    make_asset(cube, path)
    asset = read(path)
    asset["nodes"][0]["translation"] = [0, 0, 0]
    asset["nodes"][2]["rotation"] = quaternion(poses[0][0])
    for node, (translation, scale) in zip(asset["nodes"][1:2] + asset["nodes"][3:], start, strict=True):
        node["translation"], node["scale"] = translation, scale
    data = bytearray()

    def accessor(rows, kind):
        offset = len(data)
        for row in rows:
            data.extend(struct.pack("<" + "f" * len(row), *row))
        views, accessors = asset["bufferViews"], asset["accessors"]
        views.append({"buffer": len(asset["buffers"]), "byteOffset": offset, "byteLength": len(data) - offset})
        accessors.append({"bufferView": len(views) - 1, "componentType": 5126, "count": len(rows), "type": kind,
                          "min": list(map(min, zip(*rows))), "max": list(map(max, zip(*rows)))})
        return len(accessors) - 1

    asset["animations"] = []
    for label, span, angles in zip(("rest", "open", "close"), (.25, opening, closing), poses, strict=True):
        times = accessor([(0,), (span / 2,), (span,)], "SCALAR")
        rotations = accessor([quaternion(angle) for angle in angles], "VEC4")
        asset["animations"].append({
            "name": label, "samplers": [{"input": times, "output": rotations, "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0, "target": {"node": 2, "path": "rotation"}}],
        })
    encoded = base64.b64encode(data).decode("ascii")
    asset["buffers"].append({"byteLength": len(data), "uri": "data:application/octet-stream;base64," + encoded})
    save(path, asset)


def prepare(output):
    directory = output / "project"
    shutil.copytree(TEMPLATE, directory, ignore=shutil.ignore_patterns(".azure"))
    assets = directory / "assets"
    cube = assets / "cube.gltf"
    model(cube, assets / "operator.gltf",
          (((0, -.3, 0), (.40, .75, .30)), ((.31, 0, 0), (.58, .16, .18)),
           ((0, .38, 0), (.34, .34, .32))),
          .8, .65, ((0, 0, 0), (0, 70, 0), (0, -54, 0)))
    model(cube, assets / "swivel.gltf",
          (((0, -.25, 0), (.42, .26, .35)), ((.21, 0, 0), (.64, .20, .36)),
           ((.43, .23, 0), (.16, .60, .32))),
          .45, .35, ((0, 0, 0), (0, 38, 0), (0, -30, 0)))
    model(cube, assets / "vent.gltf",
          (((0, -.35, 0), (.22, .56, .27)), ((.35, 0, 0), (.71, .50, .12)),
           ((.65, 0, 0), (.12, .58, .17))),
          .5, .4, ((0, 0, 0), (0, 26, 58), (58, 26, 0)))

    idle = {"name": "idle", "clip": 0, "loop": False}
    states = [idle, {"name": "open", "clip": 1, "loop": False}, {"name": "close", "clip": 2, "loop": False}]
    save(assets / "operator.json", dict(schemaVersion=1, initial="idle", states=[idle], transitions=[]))
    save(assets / "swivel.json", dict(schemaVersion=3, initial="idle", states=states, transitions=[], timeline=[
        {"from": "open", "to": "idle", "afterSeconds": .45, "publishState": True},
        {"from": "close", "to": "idle", "afterSeconds": .35, "publishState": True},
    ]))
    save(assets / "vent.json", dict(schemaVersion=1, initial="idle", states=states, transitions=[]))
    scene = read(assets / "inspection.azurelevel")
    scene.update(id="vent-operator", resources=[dict(id=node, asset=f"assets:/{node}.gltf") for node in NODES])
    scene["nodes"] = [dict(id=node, resourceId=node, components={
        "azure.transform": component("azure.transform", translation=[x, 0, -.7]),
        "azure.animator": component("azure.animator", asset=f"assets:/{node}.json", state="idle"),
    }) for node, x in zip(NODES, (-.92, .08, .96), strict=True)]
    scene["nodes"].append(dict(id="vent-console", components={
        "azure.transform": component("azure.transform"),
        "azure.script": component("azure.script", asset="assets:/action-driver.lua"),
    }))
    save(assets / "vent.azurelevel", scene)
    fixture = Path(__file__).with_name("fixtures") / "vent-action-bindings.json"
    config = read(fixture)
    shutil.copyfile(fixture, output / "bindings.json")
    inputs = output / "generated"
    assert write_bindings(config, scene, assets, inputs) == "assets:/operator.json"
    shutil.copyfile(inputs / "actor-graph.json", assets / "operator.json")
    shutil.copyfile(inputs / "action-driver.lua", assets / "action-driver.lua")
    project = directory / "project.azureproject"
    data = read(project)
    data.update(name="Vent Operator", startupScene="assets:/vent.azurelevel")
    data["runtime"]["input"] = {"open-vent": [70], "close-vent": [71]}
    data["runtime"]["systems"] = [item for item in data["runtime"]["systems"] if item["id"] != "interaction"]
    save(project, data)
    return project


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
