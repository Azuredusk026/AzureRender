"""Bind both source humanoid actions to the same production dispatch as the room props."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile


def load(path):
    return json.loads(path.read_bytes())


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()


def assemble(room, pipeline, catalog, source, probe, output):
    sys.path.insert(0,str(pipeline))
    from tools.build_face_sdf import parse_glb,write_glb
    from tools.npr_room.catalog_storage import publish_directory
    from tools.npr_room.room_geometry import copy_room_asset
    from tools.npr_room.skinned_mesh_export import UnityScene
    from tools.npr_room.smalltalk_room import append_poses
    from tools.npr_room.story_body_morphs import append_weights
    from tools.npr_room.verify_timer_motion import verify
    if output.exists() or output.is_relative_to(room) or room.is_relative_to(output):
        raise ValueError("Expected a new room outside the input")
    inputs=load(probe/"inputs.json")
    original=catalog/"timer-motion-reference/timer-voice-rig.json"
    assert digest(original)==inputs["rig"]
    batch=probe/"Unity/timer-voice-samples-window.json.gz"
    assert digest(batch)==inputs["samples"]
    with gzip.open(batch,"rt",encoding="utf-8-sig") as file:
        clips=json.load(file)["clips"]
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        temp=Path(work)
        target=temp/"room"
        shutil.copytree(room,target,copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
        assets=target/"assets"
        states=[r["state"] for r in inputs["clips"]]
        first,parts=append_poses(assets,load(original),clips,[(s,False) for s in states],temp)
        graph_file=assets/"heroine/humanoid-motion.json"
        graph=load(graph_file)
        for row,state in zip(graph["states"][-2:],states,strict=True):
            assert row["name"]=="story-"+state
            row["name"]=state
        graph_file.write_text(json.dumps(graph,separators=(",",":"))+"\n",encoding="utf8")
        motions={state:dict(clipIndex=first+i,name=clip["name"],frames=len(clip["frames"]),
                            rate=clip["rate"],length=clip["length"])
                 for i,(state,clip) in enumerate(zip(states,clips,strict=True))}
        receipt=target/"window-heroine-receipt.json"
        proof=dict(rigSHA256=inputs["rig"],sampleBatches=[dict(file=batch.name,sha256=inputs["samples"])],
                   motions=motions,parts=parts,source=inputs)
        receipt.write_text(json.dumps(proof),encoding="utf8")
        proof["nativeBody"]=verify(target,batch.parent,original,receipt.name)
        face=assets/"heroine/face.glb"
        model,content=parse_glb(face)
        binary=bytearray(content)
        node,=[i for i,n in enumerate(model["nodes"]) if n.get("name")=="Face" and "mesh" in n]
        for index,(entry,clip) in enumerate(zip(inputs["clips"],clips,strict=True)):
            path=source/entry["path"]
            assert digest(path)==entry["sha256"]
            animation=model["animations"][first+index]
            result=append_weights(model,binary,animation,UnityScene(path).read(7400000),node)
            motions[entry["state"]]["facialChannels"]=result["bindings"]
        model["buffers"][0]["byteLength"]=len(binary)
        write_glb(temp/"face-weights.glb",model,bytes(binary))
        (temp/"face-weights.glb").replace(face)
        parts["face"]["sha256"]=digest(face)
        existing=load(room/"assets/heroine/humanoid-motion.json")
        assert graph["states"][:-2]==existing["states"]
        assert {k:v for k,v in graph.items() if k!="states"}=={k:v for k,v in existing.items() if k!="states"}
        for part,record in parts.items():
            relative=Path("assets/heroine")/(part+".glb")
            original_model,original_bytes=parse_glb(room/relative)
            mounted,mounted_bytes=parse_glb(target/relative)
            assert mounted_bytes.startswith(original_bytes)
            assert original_model["animations"]==mounted["animations"][:-2]
            for key in ("meshes","nodes","skins","materials"):
                assert original_model.get(key)==mounted.get(key)
            record["inputSHA256"]=digest(room/relative)
        proof["preservedClipsPerPart"]=first
        proof["graphSHA256"]=digest(graph_file)
        receipt.write_text(json.dumps(proof,indent=2)+"\n",encoding="utf8")
        publish_directory(target,output)


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for f in ("room","pipeline","source","catalog","probe","output"):
        p.add_argument("--"+f,type=Path,required=True)
    assemble(**{k:v.resolve() for k,v in vars(p.parse_args()).items()})
