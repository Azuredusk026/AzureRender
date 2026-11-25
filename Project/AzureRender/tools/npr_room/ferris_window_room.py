"""Bind source case 25, its original wheel animation and the points ledger to the normal room."""
import argparse
import math
from pathlib import Path
import shutil
import struct
import tempfile

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.birthday_story_room import EXAMPLES
from tools.npr_room.build_city_window import bake_city_material, verified_path
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.skinned_mesh_export import UnityScene, add_accessor
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.sweets_window_room import load
from tools.npr_room.window_scene_inventory import ROOM_SCENE


def animate(path, clip):
    doc, buffer = parse_glb(path)
    data = bytearray(buffer[:doc["buffers"][0]["byteLength"]])
    duration = clip["m_AnimationClipSettings"]["m_StopTime"]
    if duration != 600 or not clip["m_AnimationClipSettings"]["m_LoopTime"] or doc.get("animations"):
        raise ValueError("Unexpected wheel animation duration or loop")
    nodes = doc["nodes"]
    root, = [i for i,n in enumerate(nodes) if n["name"] == "m_env_ferriswheel" and "children" in n]
    times = list(range(0,601,5))
    timestamps = add_accessor(doc,data,struct.pack("<121f",*times),len(times),"SCALAR",5126)
    doc["accessors"][timestamps].update(min=[0],max=[duration])
    samplers, channels = [], []
    for track in clip["m_EulerCurves"]:
        node = root
        for name in track["path"].split("/"):
            node, = [i for i in nodes[node]["children"] if nodes[i]["name"] == name]
        first,last = track["curve"]["m_Curve"]
        speed = first["outSlope"]["z"]
        if (first["time"] != 0 or last["time"] != duration or any(first["value"].values()) or
            last["value"] != dict(x=0,y=0,z=speed*duration) or last["inSlope"]["z"] != speed or
            first["weightedMode"] or last["weightedMode"]):
            raise ValueError(f"Unexpected wheel Euler curve: {track['path']}")
        quats = bytearray()
        for t in times:
            angle = math.radians(t*speed)/2
            quats.extend(struct.pack("<4f",0,0,math.sin(angle),math.cos(angle)))
        rotations = add_accessor(doc,data,quats,len(times),"VEC4",5126)
        channels.append(dict(sampler=len(samplers),target=dict(node=node,path="rotation")))
        samplers.append(dict(input=timestamps,output=rotations,interpolation="LINEAR"))
    if len(channels) != 33:
        raise ValueError("Expected wheel and 32 gondolas")
    doc["animations"] = [dict(name=clip["m_Name"],samplers=samplers,channels=channels)]
    doc["buffers"][0]["byteLength"]=len(data)
    write_glb(path,doc,bytes(data))


def stage(source,catalog,room,output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected an independent room")
    locks=catalog/"source-lock"
    windows=load(locks/"window-scenes.json")
    case=windows["cases"]["25"]
    if case["name"]!="FerrisWheel" or digest(source/ROOM_SCENE)!=windows["roomSceneSHA256"]:
        raise ValueError("Expected original Ferris wheel scene")
    row,=case["renderers"]
    rig=load(catalog/"deformer-catalog/deformer-catalog.json")["variants"][f"{ROOM_SCENE}:{row['component']}"]
    if not row["activeWhenSelected"] or not row["enabled"] or rig["sourceGuid"]!=row["mesh"]["guid"]:
        raise ValueError("Unexpected wheel skin")
    scene=UnityScene(source/ROOM_SCENE)
    parent = scene.read(row["transform"])["m_Father"]["fileID"]
    go = scene.read(scene.read(parent)["m_GameObject"]["fileID"])
    animator,=[scene.read(c["component"]["fileID"]) for c in go["m_Component"] if scene.documents[c["component"]["fileID"]][0]==95]
    controller=source/"Assets/AnimatorController/m_env_ferriswheel.controller"
    animation=source/"Assets/AnimationClip/anim_env_ferriswheel.anim"
    guid=Path(str(animation)+".meta").read_text().split("guid: ")[1].split()[0]
    if (animator["m_Controller"]["guid"] not in Path(str(controller)+".meta").read_text() or
        guid not in controller.read_text(encoding="utf-8-sig")):
        raise ValueError("Wheel controller does not bind the specified clip")
    mat,=row["materials"]
    surface=load(locks/"material-catalog.json")["slots"][mat["guid"]]
    if digest(source/surface["source"])!=surface["sourceSHA256"]:
        raise ValueError("Different wheel material")
    images=catalog/"image-catalog"
    slots=load(images/"image-catalog.json")["slots"]
    textures={}
    for key in ("_MainTex","_EmissionMap"):
        identity=surface["properties"]["m_TexEnvs"][key]["m_Texture"]["guid"]
        image=slots[identity]
        textures[identity]={**image,"payload":verified_path(images,image).read_bytes()}
    unlock=load(locks/"unlock-catalog.json")
    wallet={k:[v["cost"],v.get("expires","")] for table in ("environment","decoration")
            for k,v in unlock[table].items() if v["policy"]=="purchase"}
    assert wallet["FerrisWheel"]==[1000,""]
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        project=Path(temp)/"room"
        shutil.copytree(room,project,copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
        assets=project/"assets"
        mesh=assets/"ferris-wheel.glb"
        maps=bake_city_material(verified_path(catalog/"deformer-catalog",rig),surface,textures,mesh,cutout=True)
        animate(mesh,UnityScene(animation).read(7400000))
        write(assets/"wheel-animation.json",dict(schemaVersion=1,initial="turn",states=[dict(name="turn",clip=0,loop=True)],transitions=[]))
        level=load(assets/"room.azurelevel")
        level["resources"].append(dict(id="ferris-model",asset="assets:/ferris-wheel.glb"))
        level["nodes"].append(dict(id="window-ferris-wheel",name=case["rootName"],resourceId="ferris-model",components={
            "azure.animator":dict(type="azure.animator",version=1,data=dict(asset="assets:/wheel-animation.json",state="turn")),
            "azure.renderable":dict(type="azure.renderable",version=1,data=dict(visible=False))}))
        write(assets/"room.azurelevel",level)
        script=assets/"ambient.lua"
        text=script.read_text(encoding="utf-8")
        lang=load(room/"language-receipt.json")
        label,=[r for r in load(locks/"story-inventory.json")["localization"] if r["ID"]=="ui_enviroment_ferriswheel_01"]
        labels=[label[k] for k in sorted(lang["languages"],key=lang["languages"].get)]
        assert text.count("function init()")==1 and text.count("function update(dt)")==1
        prefix="\n".join(((EXAMPLES/"room-wallet.lua").read_text(encoding="utf-8"),
                         (EXAMPLES/"ferris-window.lua").read_text(encoding="utf-8"),"local ferris",
                         "local wheelCatalog = "+lua_value(wallet),"local wheelLabels = "+lua_value(labels)))
        text=text.replace("function init()",prefix+"\nfunction init()\n    ferris = new_ferris_window(self, wheelCatalog, wheelLabels, "+str(lang["default"])+")")
        script.write_text(text.replace("function update(dt)","function update(dt)\n    ferris:update()"),encoding="utf-8",newline="\n")
        ui=assets/"timer.rml"
        tag='<div id="ambient-panel" style="display: none;">'
        text=ui.read_text(encoding="utf-8")
        assert text.count(tag)==1
        ui.write_text(text.replace(tag,tag+'\n<button id="ferris-window" data-action="ferris-window"></button>'
                                   '<button id="ferris-buy" data-action="ferris-buy" style="display:none;"></button>'),
                      encoding="utf-8",newline="\n")
        descriptor=load(project/"project.azureproject")
        descriptor["runtime"]["input"].update({"ferris-window":[],"ferris-buy":[]})
        write(project/"project.azureproject",descriptor)
        write(project/"ferris-window-receipt.json",dict(case=25,cost=wallet["FerrisWheel"][0],sourceSceneSHA256=windows["roomSceneSHA256"],
              meshSHA256=rig["sha256"],textures=maps,animationSHA256=digest(animation),controllerSHA256=digest(controller),
              bakedSHA256=digest(mesh),renderer=row["component"],duration=600,tracks=33))
        publish_directory(project,output)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    for key in ("source","catalog","room","output"):
        cli.add_argument("--"+key,type=Path,required=True)
    stage(**vars(cli.parse_args()))
