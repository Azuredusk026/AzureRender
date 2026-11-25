"""Compare the assembled face channels and the Player's sparse expression layer against Unity."""
import argparse
import gzip
import json
from pathlib import Path
import sys

import numpy as np


def compressed(path):
    with gzip.open(path, "rt", encoding="utf-8-sig") as stream:
        return json.load(stream)


def verify_clips(room, original, source):
    from tools.build_face_sdf import parse_glb
    from tools.npr_room.reference_inventory import digest
    from tools.npr_room.verify_timer_motion import accessor

    receipt = json.loads((room / "penguin-layer-receipt.json").read_bytes())
    face = Path("assets/heroine/face.glb")
    assert digest(room / face) == receipt["outputFace"]
    assert digest(original / face) == receipt["sourceFace"]
    old, old_binary = parse_glb(original / face)
    new, binary = parse_glb(room / face)
    assert binary.startswith(old_binary)
    for field in ("skins", "nodes", "materials", "meshes"):
        assert old[field] == new[field]
    targets = new["meshes"][0]["extras"]["targetNames"]
    assert targets == source["targets"] and len(targets) == 57
    changed = {int(i): record for i,record in receipt["body"].items()}
    assert set(changed) == {0,37,38,39}
    samples = {clip["name"]:clip for clip in source["clips"]}
    assert set(samples) == {record["name"] for record in changed.values()}
    errors = {}
    for index,(previous,clip) in enumerate(zip(old["animations"], new["animations"], strict=True)):
        if index not in changed:
            assert previous == clip
            continue
        record = changed[index]
        channels = clip["channels"]
        assert previous["channels"] == channels[:-1] and channels[-1]["target"]["path"] == "weights"
        assert previous["samplers"] == clip["samplers"][:-1]
        sampler = clip["samplers"][channels[-1]["sampler"]]
        native = samples[clip["name"]]
        times = np.array([row["seconds"] for row in native["frames"]])
        expected = np.array([row["weights"] for row in native["frames"]]) / 100
        keys = np.array(accessor(new,binary,sampler["input"],1)).ravel()
        values = np.array(accessor(new,binary,sampler["output"],1)).reshape(-1,len(targets))
        assert len(keys) == record["samples"] and abs(keys[-1]-native["duration"]) < 1e-5
        actual = np.array([np.interp(times,keys,col) for col in values.T]).T
        error = float(np.max(np.abs(actual-expected)))
        assert error < 1e-5, (clip["name"],error)
        errors[clip["name"]] = dict(values=expected.size, maxAbsoluteError=error)
    return errors


def layer_errors(trace, reference):
    targets = reference["targets"]
    errors = []
    row_errors = {}
    for row,frame in zip(trace,reference["frames"],strict=True):
        assert row[0] == frame["frame"] and (row[1] if row[3] else 0) == frame["row"]
        mask = row[13]
        assert len(mask) == len(targets) == len(frame["baseWeights"]) == 57
        for i,(override,base,final) in enumerate(zip(mask,frame["baseWeights"],frame["weights"],strict=True)):
            value = base/100 if override is False else override
            if targets[i] in row[14]:
                value += base/100
            error = abs(value-final/100)
            observation = (error,row[0],targets[i],value,final/100)
            errors.append(observation)
            row_errors[row[1]] = max(row_errors.get(row[1],observation),observation)
    assert errors
    worst = max(errors)
    return dict(compared=len(errors),maximum=worst,perRow=row_errors)


def joint_errors(trace, reference, catalog):
    from tools.npr_room.opening_look_basis import decode, encode, product, quaternion, mirrored, unit
    from tools.npr_room.verify_timer_motion import angle
    overlay = json.loads((catalog/"story-motion-reference/opening-face/plank-layer/opening-face-with-plank.json").read_bytes())
    look = {}
    for part in overlay["program"]["look"]["targets"]:
        joints = []
        for binding in part["joints"]:
            info = json.loads(binding["prefix"]+"]}")
            basis = (np.array(info["zero"]),np.array(info["axes"]),info["rates"])
            joints.append((info["path"].split("/")[-1],basis))
        look[part["node"]] = joints
    errors = {}
    count = 0
    hip_error = (0.,0)
    for row,frame in zip(trace,reference["frames"],strict=True):
        # Runtime absolute morphs and joint deltas are observable. Compose rotations on the
        # independently sampled source base to isolate errors in the overlay from clip timing.
        deltas = dict(row[6])
        gaze = dict(zip((key for key,_ in look["heroine-body"]),row[5]))
        if len(row) >= 19:
            deltas.update(row[15])
            gaze.update(zip((key for key,_ in look["heroine-face"]),row[16]))
        if len(row)>=20:
            assert row[17] and "baseHips" in frame
            base = np.array([frame["baseHips"][axis] for axis in "xyz"])*[1,1,-1]
            expected = np.array([frame["hips"][axis] for axis in "xyz"])*[1,1,-1]
            actual = base+np.fromstring(row[17],sep=",")
            hip_error=max(hip_error,(float(np.linalg.norm(actual-expected)),row[0]))
        bases = dict(look["heroine-face"])
        for index,joint in enumerate(reference["joints"]):
            if joint not in deltas and joint not in gaze and joint == "Character_Head" and len(row)<19:
                continue
            actual = np.array(mirrored(quaternion(frame["baseJoints"][index])))
            if joint in gaze:
                basis = bases[joint]
                offsets = np.fromstring(gaze[joint],sep=",")
                actual = encode((np.array(decode(actual,basis))+offsets).tolist(),basis)
            if joint in deltas:
                actual = product(actual,unit(np.fromstring(deltas[joint],sep=",")))
            expected = mirrored(quaternion(frame["joints"][index]))
            discrepancy = angle(actual,expected)
            worst = (discrepancy,row[0],row[1])
            errors[joint] = max(worst,errors.get(joint,worst))
            count += 1
    return dict(rotations=count,maximumDegrees=max(errors.values()),byJoint=errors,hipTranslationMax=hip_error)


def main(args):
    sys.path.insert(0,str(args.pipeline))
    reference = compressed(args.reference / "penguin-source.json.gz")
    result = dict(body=verify_clips(args.room,args.original,compressed(args.reference/"story-body-face-clips.json.gz")),
                  facial=layer_errors(compressed(args.play/"expressions.json.gz"),reference),
                  joints=joint_errors(compressed(args.play/"expressions.json.gz"),reference,args.catalog))
    args.output.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print(json.dumps(result))
    assert result["joints"]["maximumDegrees"][0] < .1, result["joints"]["maximumDegrees"]
    assert result["joints"]["hipTranslationMax"][0] < .0005, result["joints"]["hipTranslationMax"]
    assert result["facial"]["maximum"][0] < .0001, result["facial"]["maximum"]



if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("pipeline","room","original","reference","play","output","catalog"):
        parser.add_argument("--"+field,type=Path,required=True)
    main(parser.parse_args())
