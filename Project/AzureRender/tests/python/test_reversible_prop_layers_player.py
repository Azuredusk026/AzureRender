"""Replay an authored sash and independent pose channels through the Release Player."""

import engine_paths
import argparse
import json
import math
import os
from pathlib import Path
import subprocess

import numpy as np

from bind_animation_actions import lua, write_bindings
from test_bound_animation_player import FPS, prepare as prepare_vent
from project_data import digest, read, save


FRAMES = 164
# Close is denied at frame 10 by the sash and at frame 80 by the active swivel.
BLOCKED_CLOSES = (10, 80)
INPUTS = ((8, 70), (10, 71), (27, 71), (42, 70), (55, 70), (80, 71), (105, 71))
# One local bone per layer, with the head and eyes descending from the upper body.
LAYERS = ((3, 3, 40, 32), (4, 1, 52, 45), (5, 2, 34, 24), (6, 2, 34, 24))


def prepare(output, inspector):
    project = prepare_vent(output)
    assets = project.parent / "assets"
    actor = assets / "operator.gltf"
    rig = read(actor)
    nodes = rig["nodes"]
    nodes[0].update(name="operator", children=[1, 2])
    nodes[2].update(name="body", children=[3])
    nodes[3].update(name="upper", children=[4])
    nodes[4].update(name="head", translation=[.02, 1.8, 0], children=[5, 6])
    for name, x in (("leftEye", -.5), ("rightEye", .5)):
        nodes.append(dict(name=name, translation=[x, .1, .8], scale=[.28, .28, .15], mesh=2))
    save(actor, rig)
    inspect_report = output / "rig.json"
    subprocess.run([inspector, "--inspect", actor, inspect_report], check=True)
    inspected = read(inspect_report)
    layers = [dict(id=inspected["nodes"][joint]["name"], path=inspected["nodes"][joint]["path"],
                   axis=axis, period=period, degrees=degrees)
              for joint, axis, period, degrees in LAYERS]

    mesh = read(assets / "vent.gltf")
    # The visible sash swings about its scene origin. The swivel exposes the delayed cue.
    scene = read(assets / "vent.azurelevel")
    scene["resources"].append(dict(id="sash", asset="assets:/sash.gltf"))
    sash = next(node for node in scene["nodes"] if node["id"] == "vent")
    sash["resourceId"] = "sash"
    # Keep a clip for the state clock, using identical poses at all endpoints.
    # The scene transform remains the sole writer of the physical hinge angle.
    graph = read(assets / "vent.json")
    for state in graph["states"]:
        state["clip"] = 0
    save(assets / "vent.json", graph)
    mesh["animations"] = mesh["animations"][:1]
    save(assets / "sash.gltf", mesh)
    save(assets / "vent.azurelevel", scene)

    config = read(output / "bindings.json")
    opening, closing = config["actions"]
    opening["interrupts"], closing["interrupts"] = ["close"], ["open"]
    closing["requires"] = [closing["requires"], {"node": "swivel", "states": ["idle"]}]
    opening["events"] = [dict(time=.10, node="vent", state="open"),
                         dict(time=.45, node="swivel", state="open")]
    closing["events"] = [dict(time=.10, node="vent", state="close"),
                         dict(time=.45, node="swivel", state="close")]
    save(output / "interrupt-bindings.json", config)
    generated = output / "interrupt-generated"
    driver = assets / "action-driver.lua"
    # prepare_vent includes the graph for the default route. Its outgoing
    # timelines are compatible with the interrupted route.
    write_bindings(config, scene, assets, generated)
    driver.write_text(
        (generated / "action-driver.lua").read_text(encoding="utf-8") +
        "\nlocal overlay_layers = " + lua(layers) +
        "\nlocal overlay_fingerprint = " + lua(inspected["skeletonFingerprint"]) + "\n" +
        ((engine_paths.TOOLS / 'fixtures') / "vent-independent-layers.lua").read_text(encoding="utf-8"),
        encoding="utf-8",
    )
    save(output / "input.json", dict(schemaVersion=1, actions=[
        dict(frame=frame+offset, action="key", key=key, down=offset==0)
        for frame, key in INPUTS for offset in range(2)]))
    save(output / "pose-request.json", dict(frameLimit=FRAMES+2, nodes=[
        dict(id="operator", joints=[2, 3, 4, 5, 6]), dict(id="vent", joints=[2]), dict(id="swivel")]))
    return project


def play(player, project, output):
    env = dict(os.environ, AZURE_RENDER_POSE_TRACE=str(output / "pose-request.json"))
    command = [player, "--project", project, "--game-actions", output / "input.json",
               "--runtime-report", output / "runtime.json", "--width", "640", "--height", "360",
               "--capture-dir", output / "frames", "--capture-fps", str(FPS),
               "--capture-frames", str(FRAMES), "--qa-camera", "full-body-front", "--qa-animation"]
    with (output / "player.log").open("wb") as log:
        subprocess.run(command, cwd=output, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)


def edges(values):
    return [(i, value) for i, value in enumerate(values) if not i or value != values[i-1]]


def verify(output):
    runtime = read(output / "runtime.json")
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"], (
        runtime["scriptErrors"], runtime["presentationErrors"])
    assert runtime["replayedActions"] == 2*len(INPUTS)
    trace = output / "pose-frames.jsonl"
    rows = [json.loads(line) for line in trace.read_text(encoding="utf-8").splitlines()]
    assert [row["frame"] for row in rows] == list(range(FRAMES))
    poses = [row["nodes"] for row in rows]
    actor = [row["operator"]["animation"] for row in poses]
    actor_edges = edges([row["clip"] for row in actor])
    assert [clip for _, clip in actor_edges] == [0, 1, 2, 1, 0, 2, 0], actor_edges
    for row, expected in zip((actor_edges[i] for i in (1, 2, 3, 5)), (8, 27, 42, 105), strict=True):
        assert abs(row[0] - expected) <= 1, (row, expected)
    assert all(actor[i]["clip"] == 1 for frame in BLOCKED_CLOSES for i in (frame - 1, frame, frame + 1))
    assert all(poses[i]["swivel"]["animation"]["clip"] == clip
               for frame, clip in zip(BLOCKED_CLOSES, (0, 1), strict=True)
               for i in (frame - 1, frame, frame + 1))
    marker = edges([row["swivel"]["animation"]["clip"] for row in poses])
    assert [clip for _, clip in marker] == [0, 1, 0, 2, 0], marker
    assert abs(marker[1][0] - (actor_edges[3][0] + 26)) <= 1, marker
    assert abs(marker[3][0] - (actor_edges[5][0] + 26)) <= 1, marker
    assert all(actor[i]["previousClip"] in (1, 2) and actor[i]["blend"] < 1
               for i, clip in actor_edges[1:] if clip == 0)

    angles = np.array([math.degrees(math.atan2(row["vent"]["model"][4], row["vent"]["model"][0]))
                       for row in poses])
    differences = np.diff(angles)
    assert np.max(np.abs(differences)) <= 100/FPS + .001, float(np.max(np.abs(differences)))
    motions = [i for i in range(1, len(differences)) if abs(differences[i]) > .01 and
               (abs(differences[i-1]) <= .01 or differences[i]*differences[i-1] < 0)]
    assert len(motions) == 4, motions
    assert [int(np.sign(differences[i])) for i in motions] == [1, -1, 1, -1]
    assert all(abs(i - expected) <= 1 for i, expected in zip(motions, (13, 32, 47, 110), strict=True)), motions
    assert 3 < angles[motions[1]] < 64 and 3 < angles[motions[2]] < angles[motions[1]], angles[motions]
    assert np.max(np.abs(angles[93:105]-64)) < 1e-3 and abs(angles[-1]) < 1e-3

    rotations = {joint: np.asarray([next(track["localRotation"] for track in row["operator"]["joints"]
                                        if track["index"] == joint) for row in poses])
                 for joint, _, _, _ in LAYERS}
    for joint, axis, _, _ in LAYERS:
        np.testing.assert_allclose(np.delete(rotations[joint][:, :3], axis-1, axis=1), 0, atol=1e-6)
        np.testing.assert_allclose(np.linalg.norm(rotations[joint], axis=1), 1, atol=1e-6)
    weights = {joint: np.degrees(2*np.arctan2(rotations[joint][:, axis-1], rotations[joint][:, 3])) / maximum
               for joint, axis, _, maximum in LAYERS}
    assert all(pose["expressionActive"] and abs(pose["expressionWeight"]-1) < 1e-6 for pose in actor[1:])
    assert all(abs(series[0]) < 1e-6 for series in weights.values())
    lattice = np.arange(FRAMES)
    fits = []
    for offset in (-1, 0, 1):
        errors = [float(np.max(np.abs(weights[joint] -
                         (1-np.abs(2*(np.maximum(lattice+offset, 0)%period)/period-1)))))
                  for joint, _, period, _ in LAYERS]
        fits.append((max(errors), offset))
    error, offset = min(fits)
    assert error < 1e-5, fits
    assert all(np.ptp(weight[12:70]) > .8 for weight in weights.values())
    np.testing.assert_allclose(weights[5], weights[6], rtol=0, atol=1e-6)
    assert np.max(np.abs(weights[3]-weights[4])) > .3
    body = [next(track["localRotation"] for track in row["operator"]["joints"] if track["index"] == 2)
            for row in poses]
    assert np.max(np.abs(np.asarray(body)[8:99, 2])) > .2
    observations = [dict(frame=i, actor=actor[i], hingeDegrees=float(angles[i]),
                         weights={str(j): float(v[i]) for j, v in weights.items()}) for i in range(FRAMES)]
    save(output / "timing-and-weights.json", observations)
    save(output / "verification.json", dict(
        frames=FRAMES, simulationHz=FPS, inputs=INPUTS, actorEdges=actor_edges, blockedCloseFrames=BLOCKED_CLOSES,
        hingeEdges=[dict(frame=i+1, degrees=float(angles[i+1]), direction=int(np.sign(differences[i])))
                    for i in motions],
        maxHingeDegreesPerFrame=float(np.max(np.abs(differences))), delayedCueEdges=marker,
        layerNames={3:"upper", 4:"head", 5:"leftEye", 6:"rightEye"},
        maxLayerWeightError=error, layerStepOffset=offset, traceSHA256=digest(trace),
        observationsSHA256=digest(output / "timing-and-weights.json")))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--inspector", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--prepare-only", action="store_true")
    mode.add_argument("--replay-existing", action="store_true")
    mode.add_argument("--verify-only", action="store_true")
    args = parser.parse_args()
    output, player = args.output.resolve(), args.player.resolve()
    if not args.replay_existing and not args.verify_only:
        output.mkdir(exist_ok=False)
        prepare(output, args.inspector or player.with_name("AzureExpressionPoseTests.exe"))
    if not args.prepare_only and not args.verify_only:
        play(player, output / "project/project.azureproject", output)
    if not args.prepare_only:
        verify(output)


if __name__ == "__main__":
    main()
