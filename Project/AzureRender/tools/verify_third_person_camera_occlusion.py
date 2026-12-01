"""Measure captured camera positions against the original replay collision boxes."""

import argparse
import csv
import json
import math
from pathlib import Path

import numpy as np

from test_third_person_grounding import read


def closest_segment_distance(start, end, half):
    """Exact minimum distance to an axis-aligned box along a segment."""
    direction = end-start
    knots = [0.,1.]
    for axis in range(3):
        if direction[axis] != 0:
            for limit in (-half[axis],half[axis]):
                t = (limit-start[axis])/direction[axis]
                if 0<t<1:
                    knots.append(float(t))
    knots = sorted(knots)
    best = math.inf
    for left,right in zip(knots,knots[1:]):
        mid = start+direction*((left+right)*.5)
        outside = abs(mid)>half
        a = (start-np.clip(mid,-half,half))[outside]
        b = direction[outside]
        length2 = float(b@b)
        t = min(right,max(left,-float(a@b)/length2)) if length2 else left
        q = np.maximum(abs(start+direction*t)-half,0)
        best = min(best,float(q@q))
    return math.sqrt(best)


def collision_boxes(project):
    level = read(project/"assets/courtyard.azurelevel")
    boxes = []
    for node in level["nodes"]:
        components = node["components"]
        if "azure.rigid-body" not in components:
            continue
        assert components["azure.rigid-body"]["data"]["halfExtent"]==[1,1,1]
        transform=components["azure.transform"]["data"]
        angle,yaw,roll=transform["rotation"]
        assert yaw==roll==0
        radians=math.radians(angle)
        c,s=math.cos(radians),math.sin(radians)
        inverse=np.array([[1,0,0],[0,c,s],[0,-s,c]])
        boxes.append((node["id"],np.array(transform["translation"]),np.array(transform["scale"]),inverse))
    return boxes


def case(folder, trajectory=None):
    # Render samples can skip the intermediate eye of a collision-safe turn.
    command_path = folder/"command.json"
    if not command_path.is_file():
        raise ValueError("Camera clearance requires command.json from the replay")
    command = read(command_path)
    capture_rates = [value for flag, value in zip(command, [*command[1:], None]) if flag == "--capture-fps"]
    if "--fixed-frame-step" not in command or capture_rates != ["60"]:
        raise ValueError("Camera clearance requires a fixed-step 60 Hz replay with --capture-fps 60")
    report = read(folder/"runtime.json")
    frames=report["routeFrames"]
    if report.get("fixedSteps") not in (len(frames) - 1, len(frames)):
        raise ValueError("Camera clearance requires one simulation step per replay sample")
    for expected, frame in enumerate(frames, start=1):
        number = frame.get("frame")
        if type(number) is not int or number != expected:
            raise ValueError(
                f"Camera clearance requires consecutive replay frame numbers starting at 1; "
                f"expected {expected}, got {number!r}"
            )
    events=read(folder/"input.json")["actions"]
    assert len(events)==report["replayedActions"]
    boxes=collision_boxes(folder/"game")
    cameras=read(folder/"game/assets/courtyard.azurelevel")["nodes"]
    config=next(n["components"]["azure.third-person-camera"]["data"] for n in cameras if n["id"]=="camera")
    radius,shoulder=config.get("collisionRadius",.20),config.get("shoulder",.25)
    eye,aim=(np.array([f[k] for f in frames]) for k in ("camera","target"))
    arm=np.linalg.norm(eye-aim,axis=1)
    prior=np.r_[0,np.diff(arm)]
    motion=np.linalg.norm(np.diff(eye,axis=0,prepend=eye[:1]),axis=1)
    position=np.array([next(h["position"] for h in f["characters"] if h["node"]=="hero") for f in frames])
    speed=np.linalg.norm(np.diff(position[:,[0,2]],axis=0,prepend=position[:1,[0,2]]),axis=1)*60
    distance=config["distance"]
    scroll={event["frame"]:event["scroll"] for event in events if event["action"]=="camera"}
    rows=[]
    for i,f in enumerate(frames):
        distance=min(8,max(1,distance-.5*scroll.get(f["frame"],0)))
        desired=math.hypot(distance,shoulder)
        free=aim[i]+(eye[i]-aim[i])*desired/arm[i]
        center=[]
        segments=[]
        for name, origin, half, inverse in boxes:
            points=[inverse@(p-origin) for p in (eye[i],eye[max(i-1,0)],aim[i],free)]
            current,previous,pivot,desired_position=points
            q=abs(current)-half
            signed=float(np.linalg.norm(np.maximum(q,0)))+min(float(q.max()),0)
            center.append((signed-radius,name))
            segments.append(tuple((closest_segment_distance(a,b,half)-radius,name) for a,b in
                                  ((previous,current),(pivot,current),(pivot,desired_position))))
        nearest, collider=min(center)
        (chord,chord_collider),(sight,_),(nominal,_)=tuple(min(group) for group in zip(*segments))
        rows.append({"frame":f["frame"],"x":eye[i,0],"y":eye[i,1],"z":eye[i,2],
                     "actorX":position[i,0],"actorY":position[i,1],"actorZ":position[i,2],
                     "speedMps":speed[i],"obstructed":f["cameraObstructed"],"collider":collider,"chordCollider":chord_collider,
                     "eyeGapM":nearest,"chordGapM":chord,"sightGapM":sight,"nominalGapM":nominal,
                     "cameraStepM":motion[i],"armDeltaM":prior[i],"armM":arm[i],"desiredM":desired})
    if trajectory:
        with trajectory.open("w",encoding="utf-8",newline="") as f:
            writer=csv.DictWriter(f,rows[0].keys())
            writer.writeheader()
            writer.writerows(rows)
    episodes=[]
    for i in range(1,len(rows)):
        if rows[i-1]["nominalGapM"]>=0 or rows[i]["nominalGapM"]<0:
            continue
        episode={"starts":rows[i]["frame"],"end":None,"seconds":None}
        for j in range(i,len(rows)):
            if rows[j]["nominalGapM"]<0:
                break
            if rows[j]["armM"]>=rows[j]["desiredM"]-.10:
                episode.update(end=rows[j]["frame"],seconds=(j-i)/60)
                break
        episodes.append(episode)
    return {"frames":len(rows),"walkingMps":float(np.median(speed[(speed>1.8)&(speed<2.2)])),
            "maximumSpeedMps":float(speed.max()),"positionBounds":[position.min(0).tolist(),position.max(0).tolist()],
            "blockedFrames":sum(r["obstructed"] for r in rows),"shortestArmM":float(arm.min()),
            "lowestEyeGap":min(rows,key=lambda r:r["eyeGapM"]),
            "lowestSightGap":min(rows,key=lambda r:r["sightGapM"]),
            "lowestChordGap":min(rows[1:],key=lambda r:r["chordGapM"]),
            "cameraInsideFrames":[r["frame"] for r in rows if r["eyeGapM"]<-.001],
            "chordCrossingFrames":[r["frame"] for r in rows[1:] if r["chordGapM"]<-.001],
            "maximumStep":max(rows,key=lambda r:r["cameraStepM"]),
            "maximumShrinkStep":max((r for r in rows if r["armDeltaM"]<-.02),key=lambda r:r["cameraStepM"]),
            "maximumReleaseStep":max((r for r in rows if r["armDeltaM"]>.02),key=lambda r:r["cameraStepM"]),
            "recoveries":episodes}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replay",type=Path)
    parser.add_argument("trajectory",type=Path)
    args=parser.parse_args()
    try:
        metrics = case(args.replay,args.trajectory)
    except ValueError as exc:
        parser.error(str(exc))
    print(json.dumps(metrics,indent=2))
