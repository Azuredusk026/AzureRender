"""Bind an original seated rig to the public room's existing window action."""
import argparse
import base64
import json
import shutil
from math import atan2, cos, degrees, hypot, sin
from pathlib import Path

import numpy as np

from tools.npr_room.pbr_materials import write
from tools.npr_room.room_eye_binding import accessor_rows
from tools.npr_room.room_seat_contact import align, knee_for_target
from tools.npr_room.seat_study import (
    ARM_TOP, SEAT_TOP, actor, arm_elbow, component, install_box, node, pose, save_model,
)
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.retarget_animation import quaternion

CONTACT_ROOT = "room-contact"
ACTOR = "room-layered-character"
SASH = "room-window-sash"
PIVOT = "room-seat:swivel"
INPUTS = {"room-contact-turn": [85], "room-contact-rise": [89], "room-contact-view": [80]}
ARMS = (("left", 1), ("right", -1))


def read(path):
    return json.loads(path.read_bytes())


def payload(document):
    return bytearray(base64.b64decode(document["buffers"][0]["uri"].split(",", 1)[1], validate=True))


def read_sash(model):
    data = payload(model)
    sash_index, = (i for i, result in enumerate(model["nodes"]) if "mesh" in result)
    primitive = model["meshes"][model["nodes"][sash_index]["mesh"]]["primitives"][1]
    accessor = primitive["attributes"]["POSITION"]
    samples = np.asarray(accessor_rows(model, data, accessor, 3, "<f4"))
    bounds = np.stack((samples.min(axis=0), samples.max(axis=0)))
    tracks = {}
    for animation in model["animations"]:
        if animation["name"] not in ("opening", "closing"):
            continue
        channel, = animation["channels"]
        if channel["target"] != {"node": sash_index, "path": "translation"}:
            raise ValueError("The sash contact profile requires an animated sliding handle")
        track = animation["samplers"][channel["sampler"]]
        if track.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError("The sash contact profile requires linear position keys")
        times = accessor_rows(model, data, track["input"], 1, "<f4").ravel()
        offsets = accessor_rows(model, data, track["output"], 3, "<f4")
        tracks[animation["name"]] = times, offsets
    if tracks.keys() != {"opening", "closing"}:
        raise ValueError("The sash requires opening and closing tracks")
    return sash_index, bounds, tracks


def add_clip(doc, binary, name, times, keys):
    indices = {row["name"]: i for i, row in enumerate(doc["nodes"])}
    seconds = add_accessor(doc, binary, times.tobytes(), len(times), "SCALAR", 5126)
    doc["accessors"][seconds].update(min=[float(times[0])], max=[float(times[-1])])
    clip = {"name":name, "channels":[], "samplers":[]}
    for joint in keys[0]:
        translation = joint == "hips"
        values = np.asarray([key[joint] for key in keys], dtype="<f4")
        if not translation:
            for i in range(1,len(values)):
                if np.dot(values[i-1], values[i]) < 0:
                    values[i] *= -1
        values_id = add_accessor(doc, binary, values.tobytes(), len(values), "VEC3" if translation else "VEC4", 5126)
        clip["channels"].append({"sampler":len(clip["samplers"]), "target":{
            "node":indices[joint],"path":"translation" if translation else "rotation"}})
        clip["samplers"].append({"input":seconds,"output":values_id,"interpolation":"LINEAR"})
    doc["animations"].append(clip)


def install_actor(folder, bounds, offset, anchor, tracks):
    indices = actor(folder)
    model, motion = folder/"actor.gltf", folder/"actor-motion.json"
    graph = read(motion)
    gltf = read(model)
    data = payload(gltf)
    graph["states"][2]["name"] = "idle"
    for transition in graph["timeline"]:
        if transition["to"] == "standing":
            transition["to"] = "idle"
    for name, slide in (("reach-window", "opening"), ("draw-window-shut", "closing")):
        times = np.linspace(0,ACTION_SECONDS,round(ACTION_SECONDS*60)+1,dtype="<f4")
        keys = [window_pose(time, grips(bounds,offset,anchor,*tracks[slide],time-CUE_SECONDS+.025)) for time in times]
        graph["states"].append({"name":name,"clip":len(gltf["animations"]),"loop":False})
        graph["timeline"].append({"from":name,"to":"idle","afterSeconds":ACTION_SECONDS,"blendSeconds":.12,
                                  "publishState":True})
        add_clip(gltf,data,name,times,keys)
    save_model(gltf,data,model)
    write(motion,graph)
    return indices

CUE_SECONDS = .4
ACTION_SECONDS = 1.28
CHAIR_SCALE = .82
READY_YAW = -90


def ease(value):
    t = np.clip(value, 0., 1.)
    return t*t*(3-2*t)


def grips(source, translation, anchor, times, values, clock):
    # A neutral palm extends .075 forward and .045 below its wrist.
    slide = np.array([np.interp(clock, times, values[:,axis]) for axis in range(3)])
    world = (source[0]+source[1])*.5 + slide + translation
    world[0] = source[0][0]+slide[0]+translation[0]-.075*CHAIR_SCALE
    world[1] += .045*CHAIR_SCALE
    delta = (world-anchor)/CHAIR_SCALE
    return delta[[2,1,0]] * [1,1,-1]


def window_pose(time, grip):
    weight = ease(time/(CUE_SECONDS-.08))*ease((ACTION_SECONDS-time)/.31)
    shift = np.array([.46*(grip[0]+.27)*weight,-.06*weight,0.])
    keys = pose(1)
    hips = np.asarray(keys["hips"])+shift
    keys["hips"] = hips
    for side, sign in (("left", 1), ("right", -1)):
        hip = hips + [sign*.13,-.02,0]
        ankle = np.array([sign*.13,.092,-.485])
        knee = knee_for_target(hip,hip+[0,0,-.4],hip+[0,-.4,-.4],ankle)
        thigh = align([0,-1,0],knee-hip)
        calf = align([0,-1,0],ankle-knee)
        shoulder = hips + [sign*.27,.51,0]
        wrist = shoulder + [sign*.04,-.48,-.045]
        if side == "right":
            wrist = wrist*(1-weight)+grip*weight
        elbow = arm_elbow(shoulder,wrist,sign)
        upper = align([0,-1,0],elbow-shoulder)
        lower = align([0,-1,0],wrist-elbow)
        for limb, basis in (("thigh",thigh),("calf",thigh.T@calf),("foot",calf.T),
                            ("arm",upper),("forearm",upper.T@lower),("hand",lower.T)):
            keys[side+"-"+limb] = quaternion(basis)
    return keys

CONTROL = """
local actor, swivel, sash, side
local yaw, origin, goal, time = -42, -42, -42, 1.2
function init()
    actor = assert(self:find("room-layered-character"))
    swivel = assert(self:find("room-seat:swivel"))
    sash = assert(self:find("room-window-sash"))
    side = assert(self:find("room-contact-side"))
end

function update(dt)
    local state = actor:get("azure.animator", "state")
    if self:pressed("room-contact-view") then
        side:set("azure.camera", "enabled", not side:get("azure.camera", "enabled"))
    end
    if self:pressed("room-contact-turn") and state == "seated" and time >= 1.2 then
        origin, goal, time = yaw, yaw == -42 and -90 or -42, 0
        actor:set("azure.animator", "state", "swiveling")
    end
    if self:pressed("room-contact-rise") and time >= 1.2 and goal == -90
        and sash:get("azure.animator", "state") == "closed" then
        if state == "seated" then actor:set("azure.animator", "state", "rising")
        elseif state == "idle" then actor:set("azure.animator", "state", "sitting") end
    end
    if time < 1.2 then
        time = math.min(1.2, time+dt)
        local u = math.min(1, math.max(0, (time-.17)/.86))
        yaw = origin+(goal-origin)*u*u*(3-2*u)
        swivel:set("azure.transform", "rotation", {0,yaw,0})
    end
end
"""


def at(node_data, name="azure.transform"):
    return node_data["components"][name]["data"]


def ref(path):
    return f"assets:/{CONTACT_ROOT}/{path}"


def rig_prefab(anchor):
    resources = [{"id":name,"asset":ref(name+".gltf")} for name in ("pad","wood","metal")]
    fixed = node("anchor",anchor.tolist(),[CHAIR_SCALE]*3)
    rotor = node("swivel",[0,0,0],parent="anchor")
    at(rotor)["rotation"] = [0,-42,0]
    nodes = [fixed,rotor,
        node("chair",[0,SEAT_TOP-.055,.068],[.285,.055,.192],"swivel","pad"),
        node("back",[0,.73,.269],[.287,.30,.055],"swivel","pad"),
        node("column",[0,.198,.055],[.067,.175,.067],"anchor","metal"),
        node("base",[0,.038,.055],[.234,.037,.214],"anchor","metal")]
    for side,sign in ARMS:
        nodes.append(node("arm-"+side,[sign*.345,ARM_TOP-.032,-.06],[.062,.032,.182],"swivel","wood"))
        nodes.append(node("post-"+side,[sign*.345,.548,.10],[.039,.139,.039],"swivel","metal"))
    return {"schemaVersion":1,"id":"room-contact-chair","resources":resources,"nodes":nodes}


def camera(name, position, focus, enabled, priority):
    facing = np.asarray(focus)-position
    x,y,z = facing/np.linalg.norm(facing)
    yaw = atan2(-x, np.copysign(hypot(y,z),-z))
    pitch = atan2(-y/cos(yaw), -z/cos(yaw))
    roll = atan2(-sin(pitch)*sin(yaw),cos(pitch))
    result = node(name,position,**{"azure.camera":component("azure.camera",
        {"enabled":enabled,"priority":priority,"fieldOfView":44,"nearPlane":.08},2)})
    at(result)["rotation"] = [degrees(value) for value in (pitch,yaw,roll)]
    return result


def adapt(project, review=False):
    assets = project.parent/"assets"
    room_path = assets/"room.azurelevel"
    room = read(room_path)
    nodes = {row["id"]:row for row in room["nodes"]}
    original_seat, = (row for row in room["prefabs"] if row["instance"]=="room-seat")
    stock = read(assets/original_seat["asset"].removeprefix("assets:/"))
    floor = next(row for row in stock["nodes"] if row["id"]=="anchor")["components"]["azure.transform"]["data"]["translation"][1]
    sash = nodes[SASH]
    sash_ref = next(row["asset"] for row in room["resources"] if row["id"]==sash["resourceId"])
    sash_node, bounds, tracks = read_sash(read(assets/sash_ref.removeprefix("assets:/")))
    offset = np.array(at(sash)["translation"])
    rail = tracks["opening"][1]
    center = bounds[:,2].mean()+offset[2]+rail[[0,-1],2].mean()
    anchor = np.array([bounds[0,0]+offset[0]-.67, floor, center+.27*CHAIR_SCALE])
    generated = assets/CONTACT_ROOT
    generated.mkdir()
    indices = install_actor(generated,bounds,offset,anchor,tracks)
    colors = {"pad":[.12,.37,.39,1],"wood":[.38,.18,.09,1],
              "metal":[.09,.16,.19,1],"floor":[.25,.28,.27,1]}
    for name,color in colors.items():
        install_box(generated,name,color)
    write(generated/"chair.azprefab",rig_prefab(anchor))
    original_seat["asset"] = ref("chair.azprefab")
    actor_node = nodes[ACTOR]
    actor_node["parentId"] = PIVOT
    at(actor_node).clear()
    at(actor_node).update(translation=[0,0,0],rotation=[0,0,0],scale=[1,1,1])
    animator = at(actor_node,"azure.animator")
    animator.update(asset=ref("actor-motion.json"),state="seated")
    next(row for row in room["resources"] if row["id"]==actor_node["resourceId"])["asset"] = ref("actor.gltf")
    room["resources"].append({"id":"room-contact-floor","asset":ref("floor.gltf")})
    target = [float(anchor[0]+.33),float(floor+.66),float(anchor[2]-.18)]
    room["nodes"].extend([
        node("room-contact-floor",[2.45,floor-.04,.25],[1.31,.04,1.7],resource="room-contact-floor"),
        node("room-contact-controls",[0,0,0],**{"azure.script":component("azure.script",{"asset":ref("control.lua")})}),
        camera("room-contact-main",[2.25,floor+.86,-1.84],target,review,10),
        camera("room-contact-side",[1.99,floor+.94,-1.42],target,False,20),
    ])
    (generated/"control.lua").write_text(CONTROL,encoding="utf-8",newline="\n")
    binding = """
function room_character_binding()
    return {
        actors = {"room-layered-character"},
        look = {},
        opening = {duration = %s, events = {{time = %s, node = "room-window-sash", state = "opening"}}},
        closing = {duration = %s, events = {{time = %s, node = "room-window-sash", state = "closing"}}}
    }
end
""" % (ACTION_SECONDS,CUE_SECONDS,ACTION_SECONDS,CUE_SECONDS)
    (generated/"binding.lua").write_text(binding,encoding="utf-8",newline="\n")
    libraries_path = assets/"room-window-operation.azlualibs"
    libraries = read(libraries_path)
    original = libraries["libraries"].index("assets:/room-character-binding.lua")
    libraries["libraries"][original] = ref("binding.lua")
    write(libraries_path,libraries)
    descriptor = read(project)
    for name,keys in INPUTS.items():
        if any(set(keys).intersection(existing) for existing in descriptor["runtime"]["input"].values()):
            raise ValueError(f"Contact action {name} conflicts with an existing key")
        descriptor["runtime"]["input"][name] = keys
    write(project,descriptor)
    write(room_path,room)
    write(generated/"contact-map.json",{
        "actor":ACTOR,"sash":SASH,"sashJoint":sash_node,"handleBounds":bounds.tolist(),
        "actorJoints":indices,"cameraNodes":["room-camera","room-contact-main","room-contact-side"],
    })


def build_candidate(source, output, review=False):
    """Stage only application inputs into an independently writable project."""
    source = source.resolve(strict=True)
    output = output.resolve()
    if output.is_relative_to(source.parent):
        raise ValueError("The output directory must be outside the input project")
    output.mkdir()
    shutil.copytree(source.parent/"assets", output/"assets")
    project = output/source.name
    shutil.copy2(source,project)
    adapt(project,review)
    return project


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source_project", type=Path)
    parser.add_argument("output_directory", type=Path)
    parser.add_argument("--review", action="store_true")
    args = parser.parse_args()
    build_candidate(args.source_project,args.output_directory,args.review)
