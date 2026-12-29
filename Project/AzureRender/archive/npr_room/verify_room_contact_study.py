"""Check the native public-room contact replay against the actual mesh transforms."""
import argparse
import json
from pathlib import Path

import numpy as np

from tools.npr_room.room_contact_study import ACTOR, CHAIR_SCALE, SASH
from tools.npr_room.verify_seat_study import angle, matrix, separation, support, transform


def verify(folder, map_path):
    config = json.loads(map_path.read_bytes())
    bounds = np.asarray(config["handleBounds"])
    runtime = json.loads((folder/"runtime.json").read_bytes())
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"]
    rows = (folder/"pose-frames.jsonl").read_bytes().splitlines()
    actor_clips, sash_clips = [], []
    chair_yaws, window_positions, roots, hips = [], [], [], []
    palms, soles, contact, thighs, arms = [], [], [], [], []
    for line in rows:
        nodes = json.loads(line)["nodes"]
        if ACTOR not in nodes or "animation" not in nodes[ACTOR] or "animation" not in nodes[SASH]:
            continue
        actor = nodes[ACTOR]
        actor_clip, sash_clip = actor["animation"]["clip"], nodes[SASH]["animation"]["clip"]
        actor_clips.append(actor_clip)
        sash_clips.append(sash_clip)
        joints = {row["name"]:matrix(row["world"]) for row in actor["joints"]}
        model = matrix(actor["model"])
        seat = matrix(nodes["room-seat:chair"]["model"])
        floor = matrix(nodes["room-contact-floor"]["model"])
        sash = matrix(nodes[SASH]["joints"][0]["world"])
        verts = {row["index"]:row["world"] for row in actor["vertices"]}
        def samples(box):
            return np.asarray([verts[i] for i in range(24*box,24*(box+1))])
        chair_yaws.append(angle(seat))
        window_positions.append(sash[2,3])
        seat_to_local = np.linalg.inv(seat)
        scale = np.linalg.norm(seat[:3,:3],axis=0)
        roots.append(transform(model[:3,3],seat_to_local)*scale)
        if actor_clip in (0,4):
            hips.append(transform(joints["hips"][:3,3],seat_to_local)*scale)
        soles.append([support(samples(i),floor)[0] for i in (13,14)])
        for side, palm, thigh, forearm in (("left",7,9,5),("right",8,10,6)):
            arm_model = matrix(nodes["room-seat:arm-"+side]["model"])
            thighs.append(separation(samples(thigh),joints[side+"-thigh"],seat))
            arms.append(separation(samples(forearm),joints[side+"-forearm"],arm_model))
            if actor_clip in (0,4):
                gap, overlap = support(samples(palm),arm_model)
                assert overlap, side
                palms.append(gap)
        if sash_clip in (1,3):
            assert actor_clip == (5 if sash_clip == 1 else 6)
            hand = samples(8)
            lo,hi = transform(bounds,sash)
            overlap = np.minimum(hi,hand.max(axis=0))-np.maximum(lo,hand.min(axis=0))
            contact.append((sash_clip,lo[0]-hand[:,0].max(),min(overlap[1:])))
    assert len(actor_clips)>520
    def edges(clips):
        return [clip for i,clip in enumerate(clips) if i==0 or clip!=clips[i-1]]
    assert edges(actor_clips)==[0,4,0,1,2,5,2,6,2,3,0,4,0],edges(actor_clips)
    assert edges(sash_clips)==[0,1,2,3,0],edges(sash_clips)
    assert np.isclose(np.ptp(chair_yaws),48,atol=.002) and np.isclose(chair_yaws[-1],chair_yaws[0],atol=.002)
    assert np.isclose(np.ptp(window_positions),.76,atol=.0001)
    drift = np.max(np.linalg.norm(np.asarray(hips)-hips[0],axis=1))
    root_drift = np.max(np.linalg.norm(np.asarray(roots)-roots[0],axis=1))
    plant = np.asarray(soles)
    steady = np.asarray(actor_clips)!=4
    turn = np.abs(np.diff(chair_yaws))>.0001
    assert drift < .0001 and root_drift < .0001
    assert abs(plant[steady]-.002*CHAIR_SCALE).max()<.002
    assert plant[:-1][turn].min()>.008
    assert max(map(abs,palms))<.001 and min(thighs)>.001 and min(arms)>.001
    body = {"roomFrames":len(actor_clips),"seatedPelvisDriftMm":drift*1000,"rootDriftMm":root_drift*1000,
        "floorClearanceDuringSwivelMm":float(plant[:-1][turn].min())*1000,
        "maximumPalmOffsetMm":max(map(abs,palms))*1000,"thighSeparationMm":min(thighs)*1000,
        "forearmSeparationMm":min(arms)*1000,
        "sashTrack":edges(sash_clips),"actorTrack":edges(actor_clips),"sashTravelMeters":float(np.ptp(window_positions))}
    for name,clip in (("opening",1),("closing",3)):
        values = np.asarray([(gap,overlap) for mode,gap,overlap in contact if mode==clip])
        assert len(values)>=10 and abs(values[:,0]).max()<.003 and values[:,1].min()>0,(name,values)
        body[name] = {"contactFrames":len(values),"maxGapMm":float(abs(values[:,0]).max())*1000,
                      "minTangentialOverlapMm":float(values[:,1].min())*1000}
    return body


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording",type=Path)
    parser.add_argument("contact_map",type=Path)
    args=parser.parse_args()
    print(json.dumps(verify(args.recording,args.contact_map),indent=2))
