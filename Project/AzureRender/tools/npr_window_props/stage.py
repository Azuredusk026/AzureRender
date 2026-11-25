"""Mount the recovered window and chair actions on the actual room hierarchy."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import shutil
import sys
import tempfile
import uuid


def load(path):
    return json.loads(path.read_bytes())


def write(path, value):
    temporary = path.with_name(path.name+".tmp")
    temporary.write_text(json.dumps(value,ensure_ascii=False,separators=(",",":"))+"\n",encoding="utf-8")
    temporary.replace(path)


def replace_once(text, anchor, replacement):
    if text.count(anchor)!=1:
        raise ValueError(f"Expected one room hook: {anchor}")
    return text.replace(anchor,replacement)


def pose(sample):
    q=sample["chairRotation"]
    s=sample["sash"]
    if max(abs(q["x"]),abs(q["z"]),abs(s["x"]),abs(s["y"]))>1e-6:
        raise ValueError("Expected the source single-axis sash and chair")
    c=sample["chair"]
    yaw=math.degrees(2*math.atan2(-q["y"],q["w"]))
    return [-s["z"],c["x"],c["y"],-c["z"],(yaw+180)%360-180]


def stage(room, pipeline, source, output):
    sys.path.insert(0,str(pipeline))
    from tools.build_face_sdf import parse_glb,write_glb
    from tools.npr_room.catalog_storage import publish_directory
    from tools.npr_room.room_geometry import copy_room_asset
    from tools.npr_room.story_chapters import lua_value
    if output.exists() or output.is_relative_to(room) or room.is_relative_to(output):
        raise ValueError("Expected a new independent room")
    raw=source/"Unity/window-props.json"
    assert hashlib.sha256(raw.read_bytes()).hexdigest()==load(source/"source.json")["samples"]
    report=load(raw)
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        staged=Path(work)/"room"
        shutil.copytree(room,staged,copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
        assets=staged/"assets"
        level=load(assets/"room.azurelevel")
        nodes={n["id"]:n for n in level["nodes"]}
        mapped=level["sceneImports"]["RoomScene"]["nodeMap"]
        sash,seat,frame,glass=(nodes[mapped["unity-"+str(i)]] for i in (7740,7570,7176,7230))
        assert sash["name"]=="m_window_part" and seat["name"]=="m_Chair"
        assert frame["parentId"]==glass["parentId"]==sash["id"] and not sash["resourceId"]
        assert frame["resourceId"] and glass["resourceId"]
        # The shipped room's chair model contains an automatic open animation. Keep the
        # animated asset available and bind a static copy to the scene-driven chair.
        model=assets/"meshes/6b243847509b88c46a212517e0b30f36.glb"
        resource,= [r for r in level["resources"] if r["id"]==seat["resourceId"]]
        assert resource["asset"]==load(model.with_suffix(".glb.azmeta"))["id"]
        document,binary=parse_glb(model)
        assert len(document["animations"])==1 and document["animations"][0]["name"]=="anim_wild_window_1"
        del document["animations"]
        static=model.with_name("chair-window-static.glb")
        if static.exists():
            raise ValueError("The room already contains a staged window chair")
        write_glb(static,document,binary)
        guid=str(uuid.uuid5(uuid.NAMESPACE_URL,"AzureRender/npr-room/window-chair-static"))
        write(static.with_suffix(".glb.azmeta"),dict(schemaVersion=1,id=guid,dependencies=[],settings={}))
        seat["resourceId"]="room-window-chair"
        level["resources"].append(dict(id=seat["resourceId"],asset=guid))
        old=seat["components"].pop("azure.animator")
        assert old["data"]["asset"]=="assets:/chair-motion.json" and old["data"]["state"]=="window"
        write(assets/"room.azurelevel",level)
        program=dict(sash=sash["id"],chair=seat["id"],rate=report["fps"],idle=pose(report["idle"]),poses=[])
        pose_ids={}
        for key,motion in zip(("open","close","reopen"),report["motions"],strict=True):
            values=[pose(s) for s in motion["samples"]]
            assert all(abs(b[4]-a[4])<180 for a,b in zip(values,values[1:]))
            frames=[]
            for value in values:
                keyframe=tuple(value)
                if keyframe not in pose_ids:
                    program["poses"].append(value)
                    pose_ids[keyframe]=len(program["poses"])
                frames.append(pose_ids[keyframe])
            program[key]=dict(sashEvent=motion["sashEvent"],samples=frames,tidy=pose(motion["tidy"]))
        script=assets/"pomodoro.lua"
        text=script.read_text(encoding="utf-8")
        helper=Path(__file__).with_name("window-props.lua").read_text(encoding="utf-8")
        hook="local function setHeroineState(state)"
        injected=helper+"\nlocal windowProps\nlocal windowPropConfig="+lua_value(program)+"\n"+hook
        text=replace_once(text,hook,injected+"\n    if windowProps then windowProps:motion(state) end")
        text=replace_once(text,"function init()","function init()\n    windowProps = new_room_window_props(self, windowPropConfig)")
        text=replace_once(text,"function update(dt)","function update(dt)\n    windowProps:update(dt)")
        temporary=script.with_suffix(".tmp")
        temporary.write_text(text,encoding="utf-8",newline="\n")
        if temporary.stat().st_size>1024*1024:
            raise ValueError("The assembled room script exceeds the Player source limit")
        temporary.replace(script)
        write(staged/"window-props-receipt.json",dict(source=load(source/"source.json"),sash=sash["id"],
              chair=seat["id"],frame=frame["id"],glass=glass["id"],staticResource=guid,
              script=hashlib.sha256(script.read_bytes()).hexdigest()))
        publish_directory(staged,output)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("room","pipeline","source","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    stage(**{k:v.resolve() for k,v in vars(parser.parse_args()).items()})
