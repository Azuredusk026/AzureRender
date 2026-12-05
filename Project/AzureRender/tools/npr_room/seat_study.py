"""Build an original, isolated chair attachment study for AzurePlayer."""

import argparse
import base64
import json
from math import atan2, cos, pi, sin
from pathlib import Path

import numpy as np

from tools.npr_room.pbr_materials import write
from tools.npr_room.room_seat_contact import align, knee_for_target
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.retarget_animation import quaternion


ENGINE = Path(__file__).resolve().parents[2]
RIG = ENGINE / "assets_public/resource_validation/game/assets/character.gltf"
SEAT_TOP = .43
ARM_TOP = .72
PIVOT = "chair-pivot"
ACTION_FRAMES = ((51, 84), (114, 82), (208, 72), (304, 72), (393, 82), (504, 84))
POSES = ("seated", "rising", "standing", "sitting", "swiveling")
FRAME_COUNT = 630


def component(name, data, version=1):
    return {"type": name, "version": version, "data": data}


def node(name, position, scale=(1, 1, 1), parent=None, resource=None, **extra):
    result = {"id": name, "components": {"azure.transform": component("azure.transform",
        {"translation": position, "scale": scale})} | extra}
    if parent is not None:
        result["parentId"] = parent
    if resource is not None:
        result["resourceId"] = resource
    return result


def install_box(folder, name, color):
    doc = {"asset": {"version": "2.0", "generator": "AzureRender original seat study"},
           "scenes": [{"nodes": [0]}], "scene": 0, "nodes": [{"mesh": 0}], "accessors": [], "bufferViews": []}
    binary = bytearray()
    positions, normals, indices = [], [], []
    for axis in range(3):
        first, second = (axis+1) % 3, (axis+2) % 3
        for sign in (-1, 1):
            start = len(positions)
            order = [(-1,-1), (1,-1), (1,1), (-1,1)]
            for u, v in order[::sign]:
                point, normal = [0,0,0], [0,0,0]
                point[axis], point[first], point[second] = sign, u, v
                normal[axis] = sign
                positions.append(point)
                normals.append(normal)
            indices.extend(start+i for i in (0,1,2,0,2,3))
    coords = add_accessor(doc, binary, np.asarray(positions, dtype="<f4").tobytes(), 24, "VEC3", 5126)
    doc["accessors"][coords].update(min=[-1]*3, max=[1]*3)
    direction = add_accessor(doc,binary,np.asarray(normals,dtype="<f4").tobytes(),24,"VEC3",5126)
    tris = add_accessor(doc,binary,np.asarray(indices,dtype="<u2").tobytes(),36,"SCALAR",5123)
    doc["materials"] = [{"pbrMetallicRoughness":{"baseColorFactor":color,"metallicFactor":0,"roughnessFactor":.75}}]
    doc["meshes"] = [{"primitives":[{"attributes":{"POSITION":coords,"NORMAL":direction},"indices":tris,"material":0}]}]
    save_model(doc, binary, folder / (name + ".gltf"))


def save_model(doc, binary, path):
    doc["buffers"] = [{"byteLength":len(binary),"uri":"data:application/octet-stream;base64,"+
                       base64.b64encode(binary).decode("ascii")}]
    write(path, doc)


def pose(progress, *, seat=SEAT_TOP, arm=ARM_TOP, foot_lift=0.):
    """Return authored bone transforms for a supported rise with fixed ankles."""
    blend = progress*progress*(3-2*progress)
    hips = np.array([0, seat + .135 + (.899-(seat+.135))*blend, -.485*blend])
    joints = {"hips": hips.tolist()}
    for side, sign in (("left", 1), ("right", -1)):
        hip = hips + [sign*.13,-.02,0]
        foot = np.array([sign*.13,.092+foot_lift,-.485])
        knee = knee_for_target(hip, hip+[0,0,-.4], hip+[0,-.4,-.4], foot)
        thigh, calf = knee-hip, foot-knee
        first, second = (atan2(-limb[2],-limb[1]) for limb in (thigh,calf))
        for name, angle in (("thigh",first),("calf",second-first),("foot",-second)):
            joints[side+"-"+name] = [sin(angle/2),0,0,cos(angle/2)]
        shoulder = hips + [sign*.27,.51,0]
        seated = np.array([sign*.345,arm+.115,-.075])
        held = shoulder + [sign*.04,-.48,-.045]
        hand = seated*(1-blend)+held*blend + [0,.07*4*blend*(1-blend),0]
        elbow = arm_elbow(shoulder, hand, sign)
        upper = align([0,-1,0],elbow-shoulder)
        lower = align([0,-1,0],hand-elbow)
        for name, orientation in (("arm",upper),("forearm",upper.T@lower),("hand",lower.T)):
            joints[side+"-"+name] = [float(value) for value in quaternion(orientation)]
    return joints


def arm_elbow(shoulder, hand, sign):
    bend = np.array([sign*.12,-.12,-.18])
    first = bend / np.linalg.norm(bend)
    second = np.array([0.,-1.,0.])
    elbow = shoulder+first*.27
    return knee_for_target(shoulder, elbow, elbow+second*.25, hand)


def actor(folder):
    doc = json.loads(RIG.read_bytes())
    assert doc["asset"]["extras"]["license"] == "CC0-1.0"
    binary = bytearray(base64.b64decode(doc["buffers"][0]["uri"].split(",",1)[1], validate=True))
    doc["animations"] = []
    indices = {row["name"]:i for i,row in enumerate(doc["nodes"])}
    primitive, = doc["meshes"][0]["primitives"]
    colors = [(1, .72, .39, 1)]*3 + [(.46, .57, .72, 1)]*4 + [(1, .76, .45, 1)]*2
    colors += [(.38, .50, .65, 1)]*4 + [(.62, .39, .23, 1)]*2
    colors = np.repeat(np.asarray(colors,dtype="<f4"),24,axis=0)
    assert len(colors)==doc["accessors"][primitive["attributes"]["POSITION"]]["count"]
    primitive["attributes"]["COLOR_0"] = add_accessor(doc,binary,colors.tobytes(),len(colors),"VEC4",5126)
    for clip in POSES:
        moving = clip in ("rising","sitting")
        sample_count = 43 if moving else 37 if clip == "swiveling" else 0
        times = np.arange(sample_count,dtype="<f4")/30 if sample_count else np.array([0,1],dtype="<f4")
        values = np.linspace(0,1,len(times)) if moving else np.full(len(times),float(clip=="standing"))
        if clip == "sitting":
            values = 1-values
        if clip == "swiveling":
            keys = [pose(0,foot_lift=.055*sin(pi*i/(sample_count-1))) for i in range(sample_count)]
        else:
            keys = [pose(value) for value in values]
        start = add_accessor(doc,binary,times.tobytes(),len(times),"SCALAR",5126)
        doc["accessors"][start].update(min=[0],max=[float(times[-1])])
        animation = {"name":clip,"channels":[],"samplers":[]}
        for name in keys[0]:
            position = name == "hips"
            data = add_accessor(doc,binary,np.asarray([item[name] for item in keys],dtype="<f4").tobytes(),
                                len(times),"VEC3" if position else "VEC4",5126)
            animation["channels"].append({"sampler":len(animation["samplers"]),"target":{
                "node":indices[name],"path":"translation" if position else "rotation"}})
            animation["samplers"].append({"input":start,"output":data,"interpolation":"LINEAR"})
        doc["animations"].append(animation)
    save_model(doc,binary,folder/"actor.gltf")
    write(folder/"actor-motion.json", {"schemaVersion":3,"initial":"seated","transitions":[],
        "states":[{"name":name,"clip":i,"loop":False} for i,name in enumerate(POSES)],
        "timeline":[{"from":source,"to":target,"afterSeconds":seconds,"publishState":True}
                    for source,target,seconds in (("rising","standing",1.4),("sitting","seated",1.4),
                                                  ("swiveling","seated",1.2))]})
    return indices


CONTROL = '''
local actor, pivot, sash
local elapsed, yaw, turnStart, turnGoal = 1.2, 0, 0, 0
local windowAngle, windowStart, windowGoal, windowTime = 0, 0, 0, 0.8

function init()
    actor = assert(self:find("rider"))
    pivot = assert(self:find("chair-pivot"))
    sash = assert(self:find("window-hinge"))
end

local function blend(t)
    return t*t*(3-2*t)
end

function update(dt)
    local state = actor:get("azure.animator", "state")
    if self:pressed("seat-turn") and state == "seated" and elapsed >= 1.2 then
        turnStart, turnGoal, elapsed = yaw, yaw == 0 and 48 or 0, 0
        actor:set("azure.animator", "state", "swiveling")
    end
    if self:pressed("seat-rise-return") and elapsed >= 1.2 and windowTime >= 0.8 then
        if state == "seated" then actor:set("azure.animator", "state", "rising") end
        if state == "standing" and windowGoal == 0 then actor:set("azure.animator", "state", "sitting") end
    end
    if self:pressed("room-open-window") and state == "standing" and windowTime >= 0.8 then
        windowStart, windowGoal, windowTime = windowAngle, windowAngle == 0 and 65 or 0, 0
    end
    if elapsed < 1.2 then
        elapsed = math.min(1.2, elapsed + dt)
        local turn = math.min(1, math.max(0, (elapsed-0.17)/0.86))
        yaw = turnStart+(turnGoal-turnStart)*blend(turn)
        pivot:set("azure.transform", "rotation", {0, yaw, 0})
    end
    if windowTime < 0.8 then
        windowTime = math.min(0.8, windowTime + dt)
        windowAngle = windowStart+(windowGoal-windowStart)*blend(windowTime/0.8)
        sash:set("azure.transform", "rotation", {0, windowAngle, 0})
    end
end
'''


def create(root, alternate=False):
    folder = root / "assets"
    folder.mkdir(parents=True)
    indices = actor(folder)
    colors = {"wood":[.28,.12,.048,1],"metal":[.07,.15,.17,1],"pad":[.08,.29,.31,1],
              "floor":[.19,.24,.25,1],"wall":[.33,.30,.24,1],"sky":[.065,.22,.32,1],
              "rain":[.32,.53,.61,1],"marker":[.78,.46,.11,1]}
    for name,color in colors.items():
        install_box(folder,name,color)
    (folder/"seat-study.lua").write_text(CONTROL,encoding="utf-8",newline="\n")
    def box(name,p,size,material,parent=None):
        return node(name,p,size,parent,material)
    lift = .16 if alternate else 0
    yaw = -28 if alternate else 6
    support = node("chair-parent",[-.14,lift,.15])
    support["components"]["azure.transform"]["data"]["rotation"] = [0,yaw,0]
    camera_position = [3.35,1.55,-1.15] if alternate else [1.68,1.72,-3.70]
    camera_rotation = [-26,111,24.5] if alternate else [-12,151,5]
    camera = node("review-camera",camera_position,**{"azure.camera":component("azure.camera",
                  {"enabled":True,"fieldOfView":42,"nearPlane":.06,"farPlane":100})})
    camera["components"]["azure.transform"]["data"]["rotation"] = camera_rotation
    nodes = [support,node(PIVOT,[.10,0,.025],parent="chair-parent"),
        node("rider",[0,0,0],parent=PIVOT,resource="actor",**{"azure.animator":component("azure.animator",
             {"asset":"assets:/actor-motion.json","state":"seated"},3)}),
        box("chair-seat",[0,SEAT_TOP-.055,.068],[.285,.055,.192],"pad",PIVOT),
        box("chair-back",[0,.73,.269],[.287,.30,.055],"pad",PIVOT),
        box("chair-column",[0,.198,.055],[.067,.175,.067],"metal",PIVOT),
        box("chair-base",[0,.038,.055],[.234,.037,.214],"metal",PIVOT),
        box("chair-pivot-mark",[0,.075,0],[.039,.022,.039],"marker",PIVOT),
        box("floor",[0,lift-.075,-.2],[3.2,.075,2.6],"floor"),
        box("back-wall",[0,1.35,1.25],[3.2,1.35,.09],"wall"),
        box("window-back",[-1.30,1.28,1.1],[.53,.58,.037],"sky"),
        box("sill",[-1.30,.693,1.05],[.58,.035,.128],"wood"),
        node("window-hinge",[-1.80,1.28,1.06]),
        box("window-view", [.50,0,0],[.50,.53,.045],"sky","window-hinge"),
        box("window-rail-top",[.50,.55,-.06],[.51,.035,.035],"wood","window-hinge"),
        box("window-rail-bottom",[.50,-.55,-.06],[.51,.035,.035],"wood","window-hinge"),
        box("window-rail-left",[0,0,-.06],[.035,.55,.035],"wood","window-hinge"),
        box("window-rail-right",[1,0,-.06],[.035,.55,.035],"wood","window-hinge"),
        box("window-handle",[.924,0,-.082],[.055,.09,.048],"marker","window-hinge"),
        camera,node("key",[1.8,2.7,-1.5]),node("soft",[-1.9,2.3,-.7]),
        node("controls",[0,0,0],**{"azure.script":component("azure.script",{"asset":"assets:/seat-study.lua"})})]
    for i in range(12):
        rain = box(f"rain-{i}",[-1.76+.08*i,.87+.21*(i%5),1.051],[.004,.068,.006],"rain")
        rain["components"]["azure.transform"]["data"]["rotation"] = [0,0,-19]
        nodes.append(rain)
    for side,sign in (("left",1),("right",-1)):
        nodes += [box("arm-"+side,[sign*.345,ARM_TOP-.032,-.060],[.062,.032,.182],"wood",PIVOT),
                  box("post-"+side,[sign*.345,.548,.10],[.039,.139,.039],"metal",PIVOT)]
    resources = [{"id":name,"asset":"assets:/"+name+".gltf"} for name in (*colors,"actor")]
    level = {"schemaVersion":1,"id":"seat-study","sceneType":"character","nodes":nodes,"resources":resources,
        "lights":[{"id":"key","nodeId":"key","shape":{"type":"point"},"color":[1,.76,.48],"intensity":5,"radius":8},
                  {"id":"soft","nodeId":"soft","shape":{"type":"point"},"color":[.61,.82,1],"intensity":3,"radius":8}],
        "renderSettings":{"platform":False,"background":False,"antiAliasing":1,"sceneLighting":True,
                          "skyIntensity":.6,"bloomEnabled":False,"silhouetteOutline":False,"innerOutline":False}}
    write(folder/"seat-study.azurelevel",level)
    write(root/"project.azureproject",{"schemaVersion":1,"id":"660e40ad-4500-4574-b783-c9f4ddaf33f0",
        "name":"Chair and Window Study","mounts":[{"name":"assets","path":"assets"}],
        "startupScene":"assets:/seat-study.azurelevel","runtime":{"schemaVersion":1,"systems":[],"input":{
             "seat-turn":[84],"seat-rise-return":[82],"room-open-window":[72]}}})
    route = [{"frame":0,"action":"wait-level","reference":"assets:/seat-study.azurelevel","afterRevision":0,"timeoutFrames":240}]
    for frame,key in ACTION_FRAMES:
        route += [{"frame":frame+i,"action":"key","key":key,"down":value} for i,value in enumerate((True,False))]
    write(root/"actions.json",{"schemaVersion":1,"actions":route})
    return indices


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--alternate", action="store_true")
    args = parser.parse_args()
    create(args.output,args.alternate)
