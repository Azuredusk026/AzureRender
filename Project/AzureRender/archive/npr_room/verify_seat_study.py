"""Verify the chair route using AzurePlayer's raster-pose trace and runtime report."""

import argparse
import json
from pathlib import Path

import numpy as np

from tools.npr_room.seat_study import ACTION_FRAMES, FRAME_COUNT


def matrix(values):
    return np.asarray(values).reshape(4, 4, order="F")


def transform(points, model):
    return points @ model[:3, :3].T + model[:3, 3]


def angle(model):
    return np.degrees(np.arctan2(-model[2, 0], model[0, 0]))


def support(points, model):
    local = transform(points, np.linalg.inv(model))
    overlap = np.all(local[:, (0, 2)].min(axis=0) <= 1) and np.all(local[:, (0, 2)].max(axis=0) >= -1)
    gap = (local[:, 1].min()-1) * np.linalg.norm(model[:3, 1])
    return gap, overlap


def separation(points, limb, support_model):
    """Highest signed interval gap over the separating axes of two boxes."""
    a, b = limb[:3, :3].T, support_model[:3, :3].T
    b = b / np.linalg.norm(b, axis=1)[:, None]
    axes = np.vstack((a, b, np.cross(a[:, None], b).reshape(-1, 3)))
    lengths = np.linalg.norm(axes, axis=1)
    axes = axes[lengths > 1e-6] / lengths[lengths > 1e-6, None]
    projected = (points-support_model[:3, 3]) @ axes.T
    extent = np.abs(axes @ support_model[:3, :3]).sum(axis=1)
    return float(np.maximum(projected.min(axis=0)-extent, -extent-projected.max(axis=0)).max())


def verify(folder):
    report = json.loads((folder / "runtime.json").read_bytes())
    assert report["replayedActions"] == 1 + 2*len(ACTION_FRAMES) and report["animationFrames"] == FRAME_COUNT
    assert not report["scriptErrors"] and not report["presentationErrors"]
    rows = [json.loads(line)["nodes"] for line in (folder / "pose-frames.jsonl").read_bytes().splitlines()]
    assert len(rows) == FRAME_COUNT
    clips, chair, window, roots, hips, seat, hands, soles, thigh_gaps, forearm_gaps = ([] for _ in range(10))
    for nodes in rows:
        rider = nodes["rider"]
        clip = rider["animation"]["clip"]
        clips.append(clip)
        models = {name: matrix(value["model"]) for name, value in nodes.items()}
        joints = {j["name"]: matrix(j["world"]) for j in rider["joints"]}
        vertices = {v["index"]: v["world"] for v in rider["vertices"]}

        def box(index):
            start = 24*index
            return np.asarray([vertices[i] for i in range(start, start+24)])

        chair.append(angle(models["chair-seat"]))
        window.append(angle(models["window-view"]))
        seat_model = models["chair-seat"]
        seat_inverse = np.linalg.inv(seat_model)
        seat_scale = np.linalg.norm(seat_model[:3, :3], axis=0)
        roots.append(transform(models["rider"][:3, 3], seat_inverse)*seat_scale)
        hips.append(transform(joints["hips"][:3, 3], seat_inverse)*seat_scale)
        soles.append([support(box(index), models["floor"])[0] for index in (13, 14)])
        for leg, arm, forearm, side in ((9, 7, 5, "left"), (10, 8, 6, "right")):
            arm_model = models["arm-"+side]
            thigh_gaps.append(separation(box(leg), joints[side+"-thigh"], models["chair-seat"]))
            if side+"-forearm" in joints:
                forearm_gaps.append(separation(box(forearm), joints[side+"-forearm"], arm_model))
            if clip in (0, 4):
                gap, overlap = support(box(arm), arm_model)
                assert overlap
                hands.append(gap)
        if clip in (0, 4):
            gap, overlap = support(box(0), models["chair-seat"])
            assert overlap
            seat.append(gap)

    assert [v for i, v in enumerate(clips) if not i or v != clips[i-1]] == [0,4,0,1,2,3,0,4,0]
    chair, window, hips, soles = map(np.asarray, (chair, window, hips, soles))
    moving = np.abs(np.diff(chair)) > .0001
    grounded = np.asarray(clips) != 4
    drift = np.max(np.linalg.norm(hips[np.isin(clips, (0, 4))]-hips[0], axis=1))
    root_drift = np.linalg.norm(np.asarray(roots)-roots[0], axis=1).max()
    assert root_drift <= .0001
    assert drift <= .0001 and hips[:, 1].max()-hips[:, 1].min() > .32
    assert np.isclose(np.ptp(chair), 48, atol=.001) and np.isclose(chair[-1], chair[0], atol=.001)
    assert np.isclose(np.ptp(window), 65, atol=.001) and np.isclose(window[-1], window[0], atol=.001)
    assert np.abs(np.diff(window)).max() < 5 and np.abs(np.diff(chair)).max() < 3
    assert soles[:-1][moving].min() > .008 and abs(soles[grounded]-.002).max() < .001
    assert .004 < min(seat) <= max(seat) < .006 and max(map(abs, hands)) < .001
    assert min(thigh_gaps) > .002 and all(gap > .002 for gap in forearm_gaps)
    return {"frames": len(rows), "replayedActions": report["replayedActions"],
            "rootDriftMm": root_drift*1000, "seatedPelvisDriftMm": drift*1000, "seatGapMm": min(seat)*1000,
            "handGapMm": max(map(abs, hands))*1000, "turnClearanceMm": soles[:-1][moving].min()*1000,
            "minimumThighSeparationMm": min(thigh_gaps)*1000,
            "minimumForearmSeparationMm": min(forearm_gaps)*1000 if forearm_gaps else None}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture_folder", type=Path)
    print(json.dumps(verify(parser.parse_args().capture_folder), indent=2))
