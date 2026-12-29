"""Verify collision, camera and measured shoe clearance in the original courtyard."""

import argparse
import csv
import json
import math
from pathlib import Path

import numpy as np

from character_test_fixture import COURTYARD_FRAMES as FRAMES, read


def hero(observations):
    return next(value for value in observations if value["node"] == "hero")


def floor_height(project, x, z):
    nodes = read(project / "assets/courtyard.azurelevel")["nodes"]
    ramp = next(node for node in nodes if node["id"] == "ramp")
    transform = ramp["components"]["azure.transform"]["data"]
    cx, cy, cz = transform["translation"]
    sx, sy, sz = transform["scale"]
    angle = math.radians(transform["rotation"][0])
    cosine, sine = math.cos(angle), math.sin(angle)
    local_z = (z-cz-sine*sy)/cosine
    ramp_top = cy+cosine*sy-sine*local_z
    return np.where((abs(x-cx) <= sx) & (abs(local_z) <= sz), np.maximum(ramp_top,0), 0)


def measure(folder):
    report = read(folder / "runtime.json")
    frames = report["routeFrames"]
    assert len(frames) == FRAMES
    rows = np.loadtxt(folder / "geometry.csv", delimiter=",", skiprows=1).reshape(FRAMES,2,-1,6)
    assert np.array_equal(rows[:,0,0,0], np.arange(1,FRAMES+1))
    assert (rows[:,:,:,1] == np.arange(2)[None,:,None]).all()
    assert (rows[:,:,:,2] == rows[0,:,:,2]).all()
    points = rows[:,:,:,3:]
    x, y, z = points.transpose(3,0,1,2)
    floor = floor_height(folder / "game",x,z)
    clearance = (y-floor).min(axis=2)
    centers = points.mean(axis=2)[:,:,[0,2]]
    step = np.linalg.norm(np.diff(points,axis=0,prepend=points[:1]),axis=3).max(axis=2)
    terrain = np.where((floor>0).all(axis=2),1,np.where((floor>0).any(axis=2),2,0))
    characters = [hero(frame["characters"]) for frame in frames]
    foot = [hero(frame["animations"])["footPlant"]["feet"] for frame in frames]
    phase = np.array([[2 if v["planted"] else int(v["weight"]>0) for v in pair] for pair in foot])
    lift = np.array([[v["swingLift"] for v in pair] for pair in foot])
    lead = np.array([[v.get("swingLead",0) for v in pair] for pair in foot])
    prepared = np.array([[v.get("landingPrepared",False) for v in pair] for pair in foot])
    recovery = np.array([[v.get("landingRecovery",False) for v in pair] for pair in foot])
    transfer = np.array([[v.get("landingOffset",0) for v in pair] for pair in foot])
    grounded = np.array([value["grounded"] for value in characters])
    position = np.array([value["position"] for value in characters])
    lowest = y.argmin(axis=2)[:,:,None]
    px, pz = (np.take_along_axis(axis,lowest,axis=2)[:,:,0] for axis in (x,z))
    center_floor = floor_height(folder / "game",px,pz)
    rise_x = np.maximum(abs(center_floor-floor_height(folder / "game",px-.1,pz)),
                        abs(center_floor-floor_height(folder / "game",px+.1,pz)))
    rise_z = np.maximum(abs(center_floor-floor_height(folder / "game",px,pz-.1)),
                        abs(center_floor-floor_height(folder / "game",px,pz+.1)))
    continuous_swing = ((terrain==1)&(phase==0)&grounded[:,None]
                       &(abs(center_floor-position[:,1,None])<.09)&(np.hypot(rise_x,rise_z)<=.005))
    boom = np.linalg.norm(np.array([f["camera"] for f in frames])-np.array([f["target"] for f in frames]),axis=1)
    support = []
    for side in (0,1):
        boundaries = np.flatnonzero(np.diff(np.r_[False,phase[:,side]==2,False]))
        for first,last in zip(boundaries[::2],boundaries[1::2],strict=True):
            drift = float(np.linalg.norm(centers[first:last,side]-centers[first,side],axis=1).max())
            support.append({"side":side,"frames":[int(first+1),int(last)],"driftM":drift})
    return dict(frames=frames,characters=characters,position=position,grounded=grounded,phase=phase,points=points,
                lift=lift,lead=lead,prepared=prepared,recovery=recovery,transfer=transfer,terrain=terrain,
                clearance=clearance,step=step,boom=boom,support=support,
                continuousRampSwing=float(clearance[continuous_swing].min()))


def phase_stats(sample):
    output = {}
    for terrain, terrain_name in enumerate(("flat","ramp","transition")):
        values = {}
        for phase, name in enumerate(("swing","release","support")):
            mask=(sample["terrain"]==terrain)&(sample["phase"]==phase)&sample["grounded"][:,None]
            selected=sample["clearance"][mask]
            if not len(selected):
                continue
            frames, sides = np.where(mask)
            worst = selected.argmin()
            values[name]={"samples":len(selected),"lowestM":float(selected.min()),"highestM":float(selected.max()),
                         "lowestFrame":int(frames[worst]+1),"side":int(sides[worst]),
                         "maxVertexStepM":float(sample["step"][mask].max()),
                         "liftedSamples":int((sample["lift"][mask]>0).sum())}
        output[terrain_name]=values
    return output


def verify_camera(frames, character):
    """Check the actual eye path against the moving capsule, including between frames."""
    # Components may omit fields with the defaults in game::Character.
    radius = float(character.get("radius", .3))
    half = float(character.get("halfHeight", .6))
    offset = float(character.get("centerOffset", 0))
    assert radius > 0 and half > 0
    eyes = np.array([f["camera"] for f in frames], dtype=float)
    targets = np.array([f["target"] for f in frames], dtype=float)
    actors = np.array([hero(f["characters"])["position"] for f in frames], dtype=float)
    relative = eyes - actors - [0, offset, 0]
    boom = np.linalg.norm(eyes - targets, axis=1)
    assert np.isfinite(relative).all() and np.isfinite(boom).all()

    # The squared distance to a vertical segment is piecewise quadratic.
    # Its minimum occurs at an endpoint or a projection onto the axis or either cap.
    start, travel = relative[:-1], np.diff(relative, axis=0)
    def gap(t):
        point = start + travel * np.clip(t, 0, 1)
        point[:, 1] -= np.clip(point[:, 1], -half, half)
        return np.linalg.norm(point, axis=1) - radius

    def projection(origin, delta):
        length2 = np.sum(delta * delta, axis=1, keepdims=True)
        return np.divide(-np.sum(origin * delta, axis=1, keepdims=True), length2,
                         out=np.zeros_like(length2), where=length2 > 0)

    minimum = np.minimum.reduce([gap(0), gap(1), gap(projection(start[:, ::2], travel[:, ::2])),
                                 gap(projection(start - [0, half, 0], travel)),
                                 gap(projection(start + [0, half, 0], travel))])
    assert minimum.min() >= -1e-4, "Follow camera intersects the character capsule"
    blocked = [i for i in range(190, 210) if frames[i]["cameraObstructed"]]
    assert blocked, "The wall must obstruct the orbit"
    shortest = float(boom[blocked].min())
    assert shortest < radius + .15 and shortest < boom[189] - .1, "The obstructed boom must retract"
    assert boom[230] > 5.35 and not frames[230]["cameraObstructed"], "The boom must recover by frame 231"
    return {"obstructedMinimumM": shortest, "recoveredFrame231M": float(boom[230]),
            "settledM": float(boom[-1]), "minimumCapsuleClearanceM": float(minimum.min()),
            "capsuleRadiusM": radius, "capsuleHalfHeightM": half, "centerOffsetM": offset}


def verify(root, trajectory, reference=None, landing_reference=None):
    off, on = (measure(root / mode) for mode in ("off","on"))
    stats = {name:phase_stats(sample) for name,sample in (("off",off),("on",on))}
    capture = read(root/"capture.json")
    terrain = capture.get("terrain","ramp")
    profile = read(root/"on/game/assets/grounding.json")
    settings = profile["footPlant"]["soleFootprint"]["swingClearance"]
    step_aware = settings.get("stepAware",False)
    landing_enabled = settings.get("landingTransfer",False)
    for a,b in zip(off["frames"],on["frames"],strict=True):
        assert all(a[key]==b[key] for key in ("frame","camera","target","cameraObstructed","characters"))
        assert {k:v for k,v in hero(a["animations"]).items() if k!="footPlant"} == {
            k:v for k,v in hero(b["animations"]).items() if k!="footPlant"}
    assert np.array_equal(off["phase"],on["phase"])
    active=on["lift"]>0
    assert not (active & (on["phase"]==2)).any()
    assert not (active & ~on["grounded"][:,None] & ~on["prepared"]).any()
    assert not (on["prepared"] & (on["grounded"][:,None] | (off["clearance"]>=0))).any()
    assert on["lift"].max() <= settings["maximumLift"]+1e-6
    assert on["transfer"].max() <= .060001
    assert not ((on["transfer"]>0) & (~on["grounded"][:,None] | (on["phase"]==2))).any()
    assert not (on["prepared"][165:237] | on["recovery"][165:237]).any()
    leading = on["lead"]>0
    assert on["lead"].max() <= .012001 and (on["lead"] <= on["lift"]).all()
    assert (off["clearance"][active & ~leading & ~on["recovery"]] < .0001).all()
    clear = (off["clearance"] >= .0001) & (on["phase"] == 0) & ~leading & ~on["recovery"]
    assert np.array_equal(off["points"][clear],on["points"][clear])
    assert np.array_equal(off["points"][on["phase"]==2],on["points"][on["phase"]==2])
    support_drift = max(p["driftM"] for p in on["support"])
    assert len(on["support"]) >= 10 and support_drift < .02

    x, y, z = on["position"].T
    assert abs(x).max()<.01 and -4.74<z.min()<-4.70 and y.max()>.15
    assert z[140]<-3.9 and z[229]<-4.7 and z[-1]>-.30
    assert y[100]>.07 and y[320]>.06 and z[352]>z[311]
    assert abs(on["characters"][280]["rotation"][1])>175
    assert np.linalg.norm(on["position"][-1]-on["position"][-20])<.002
    assert on["characters"][-1]["grounded"] and on["characters"][-1]["state"]=="idle"
    level = read(root / "on/game/assets/courtyard.azurelevel")
    actor = next(n for n in level["nodes"] if n["id"] == "hero")
    camera = verify_camera(on["frames"], actor["components"]["azure.character"]["data"])
    assert stats["on"]["flat"]["swing"]["lowestM"]>=-.002
    assert stats["on"]["flat"]["release"]["lowestM"]>=-.002
    assert stats["on"]["ramp"]["swing"]["lowestM"]>stats["off"]["ramp"]["swing"]["lowestM"]
    assert stats["on"]["ramp"]["release"]["lowestM"]>=-.002
    assert on["continuousRampSwing"] >= -.01

    edge = {}
    if step_aware:
        assert on["continuousRampSwing"] >= -.001
        if terrain == "ramp":
            assert len(on["support"]) == 14
            assert on["clearance"][260,1] >= -.001
            edge = {"frame":261,"minimumGapM":float(on["clearance"][260,1]),
                    "frameStepM":float(on["step"][260,1]),"windowFrames":[257,266],
                    "peakWindowStepM":float(on["step"][256:266,1].max())}
        if reference:
            recorded = measure(reference/"on")
            assert recorded["position"].tolist()==on["position"].tolist()
            for before,after in zip(recorded["frames"],on["frames"],strict=True):
                assert all(before[key]==after[key] for key in ("camera","target","cameraObstructed"))
            assert support_drift <= max(p["driftM"] for p in recorded["support"]) + 1e-7
            edge["referenceGapM"] = float(recorded["clearance"][260,1])
            edge["referenceFrameStepM"] = float(recorded["step"][260,1])
            edge["referencePeakWindowStepM"] = float(recorded["step"][256:266,1].max())
            assert edge["peakWindowStepM"] <= edge["referencePeakWindowStepM"] + .002

    landing = {}
    if landing_enabled and terrain == "platform":
        assert on["prepared"][362,1] and on["recovery"][363,1] and on["transfer"][363,1]>0
        assert on["clearance"][362:365,1].min() >= -.001
        landing = {"frames":[362,366],"clearance364M":float(on["clearance"][363,1]),
                   "peakWindowStepM":float(on["step"][361:366,1].max()),
                   "offset364M":float(on["transfer"][363,1]),"lift364M":float(on["lift"][363,1]),
                   "trace":[{"frame":f,"gapM":float(on["clearance"][f-1,1]),"stepM":float(on["step"][f-1,1]),
                             "grounded":bool(on["grounded"][f-1]),"liftM":float(on["lift"][f-1,1]),
                             "offsetM":float(on["transfer"][f-1,1])} for f in range(362,367)]}
    if landing_reference:
        recorded = measure(landing_reference/"on")
        for before,after in zip(recorded["frames"],on["frames"],strict=True):
            assert all(before[k]==after[k] for k in ("characters","camera","target","cameraObstructed"))
        assert support_drift <= max(p["driftM"] for p in recorded["support"])+1e-7
        assert np.array_equal(on["points"][on["phase"]==2],recorded["points"][on["phase"]==2])
        if terrain=="platform" and landing_enabled:
            landing["referenceClearance364M"] = float(recorded["clearance"][363,1])
            landing["referencePeakWindowStepM"] = float(recorded["step"][361:366,1].max())
            assert landing["peakWindowStepM"] < landing["referencePeakWindowStepM"]
        elif terrain=="ramp":
            assert on["clearance"][260,1] >= recorded["clearance"][260,1] - 1e-5

    with trajectory.open("w",newline="",encoding="utf-8") as stream:
        writer=csv.writer(stream)
        writer.writerow(("mode","frame","foot","grounded","terrain","phase","minimumGapM","swingLiftM","swingLeadM",
                         "landingPrepared","landingRecovery","landingOffsetM",
                         "maxVertexStepM","rootX","rootY","rootZ","cameraBoomM"))
        for mode,value in (("off",off),("on",on)):
            for frame in range(FRAMES):
                for side,name in enumerate(("left","right")):
                    k=frame,side
                    writer.writerow((mode,frame+1,name,value["grounded"][frame],
                        ("flat","ramp","transition")[value["terrain"][k]],("swing","release","support")[value["phase"][k]],
                        value["clearance"][k],value["lift"][k],value["lead"][k],
                        value["prepared"][k],value["recovery"][k],value["transfer"][k],
                        value["step"][k],*value["position"][frame],value["boom"][frame]))
    return {
        "passed":True,"framesEach":FRAMES,"terrain":terrain,"sameControlAndAnimation":True,
        "clearSwingSamples":int(clear.sum()),"stepAware":step_aware,"edge":edge,
        "leadingSamples":int(leading.sum()),"maximumLeadM":float(on["lead"].max()),
        "landingTransfer":landing_enabled,"landing":landing,
        "leadingFrames":[{"frame":int(frame+1),"side":int(side),"liftM":float(on["lead"][frame,side]),
                          "baseGapM":float(off["clearance"][frame,side])}
                         for frame,side in zip(*np.where(leading),strict=True)],
        "groundedFrames":int(on["grounded"].sum()),"support":on["support"],"phaseGeometry":stats,
        "continuousRampSwingM":{mode:value["continuousRampSwing"] for mode,value in (("off",off),("on",on))},
        "walking": {"maxElevationM":float(y.max()),"wallStopZM":float(z.min()),"finalZM":float(z[-1])},
        "camera": camera,
    }


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("replays",type=Path)
    parser.add_argument("trajectory",type=Path)
    parser.add_argument("--reference",type=Path)
    parser.add_argument("--landing-reference",type=Path)
    args=parser.parse_args()
    print(json.dumps(verify(args.replays,args.trajectory,args.reference,args.landing_reference),indent=2))
