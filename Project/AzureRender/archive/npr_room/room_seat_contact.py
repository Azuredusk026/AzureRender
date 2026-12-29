"""Bake grounded feet and a seat-contact shape into selected skinned clips."""

from math import atan2, cos, pi, sin

import numpy as np

from tools.npr_room.room_eye_binding import accessor_rows
from tools.npr_room.room_seat_support import vertical_heights
from tools.npr_room.room_window_actor_clip import continuous_quaternions
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.retarget_animation import qmatrix, quaternion, rotation, world_matrices


UP = np.array([0., 1., 0.])


def unit(vector):
    return vector / np.linalg.norm(vector)


def around(axis, angle):
    x, y, z = unit(axis)
    cross = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3) + sin(angle) * cross + (1 - cos(angle)) * (cross @ cross)


def align(first, second):
    a, b = unit(first), unit(second)
    axis = np.cross(a, b)
    length = np.linalg.norm(axis)
    dot = np.dot(a, b)
    if length > 1e-10:
        return around(axis, atan2(length, dot))
    if dot > 0:
        return np.eye(3)
    basis = np.eye(3)[np.argmin(np.abs(a))]
    return around(np.cross(a, basis), np.pi)


def knee_for_target(hip, knee, ankle, target):
    """Preserve both segment lengths and use the authored bend plane."""
    thigh, shin = np.linalg.norm(knee-hip), np.linalg.norm(ankle-knee)
    toward = target - hip
    distance = np.linalg.norm(toward)
    if not abs(thigh-shin) < distance < thigh+shin:
        raise ValueError("Sole contact exceeds the authored leg reach")
    axis = toward / distance
    base = (thigh*thigh - shin*shin + distance*distance) / (2*distance)
    bend = knee-hip - np.dot(knee-hip, axis)*axis
    if np.linalg.norm(bend) < 1e-9:
        raise ValueError("Sole contact requires an authored knee bend")
    return hip + axis*base + unit(bend)*np.sqrt(max(0, thigh*thigh-base*base))


def sole_goal(ankle, toe, heel, surface, weight=1.0):
    """Align the toe and heel samples with one planar support."""
    along = toe.mean(axis=0) - heel.mean(axis=0)
    along[1] = 0
    axis = np.cross(unit(along), UP)
    forward = unit(along)
    def difference(angle):
        def minimum(points):
            local = points-ankle
            return (local[:,1]*cos(angle)+(local@forward)*sin(angle)).min()
        return minimum(heel)-minimum(toe)

    low, high = -pi/4, pi/4
    if difference(low)<0 or difference(high)>0:
        raise ValueError("Sole heel and toe require a pitch outside the support range")
    for _ in range(24):
        angle = (low+high)*.5
        if difference(angle)>0:
            low=angle
        else:
            high=angle
    turn = around(axis, (low+high)*.5*weight)
    samples = np.vstack((toe, heel))
    rotated = (samples-ankle) @ turn.T + ankle
    lift = (surface + .001 - rotated[:,1].min()) * weight
    return ankle + lift*UP, turn


class Skin:
    def __init__(self, document, binary, legs=None, hips_name="Character_Hips"):
        self.doc = document
        nodes = document["nodes"]
        self.rest = [
            (node.get("translation",(0,0,0)),node.get("rotation",(0,0,0,1)),node.get("scale",(1,1,1)))
            for node in nodes
        ]
        if any("matrix" in node for node in nodes):
            raise ValueError("Contact baking requires TRS bones")
        self.binary = binary
        self.parents = [-1]*len(nodes)
        for index,node in enumerate(nodes):
            for child in node.get("children",()):
                self.parents[child] = index
        self.mesh_node, = (index for index,node in enumerate(nodes) if "skin" in node)
        self.mesh = document["meshes"][nodes[self.mesh_node]["mesh"]]
        self.primitive, = self.mesh["primitives"]
        skin = document["skins"][nodes[self.mesh_node]["skin"]]
        self.joints = skin["joints"]
        self.bind = self.rows(skin["inverseBindMatrices"],16).reshape(-1,4,4).transpose(0,2,1)
        attrs = self.primitive["attributes"]
        positions = self.rows(attrs["POSITION"],3)
        self.position = np.column_stack((positions,np.ones(len(positions))))
        self.weights = self.rows(attrs["WEIGHTS_0"],4)
        seats = {5121:"u1",5123:"<u2",5125:"<u4"}
        self.slots = self.rows(attrs["JOINTS_0"],4,seats[document["accessors"][attrs["JOINTS_0"]]["componentType"]])
        idx = self.primitive["indices"]
        self.triangles = self.rows(idx,1,seats[document["accessors"][idx]["componentType"]]).reshape(-1,3)
        name_to_index = {node.get("name"): i for i, node in enumerate(nodes) if "name" in node}
        self.hips = name_to_index.get(hips_name)
        self.legs = {}
        if legs:
            for side, branch in legs.items():
                if all(name in name_to_index for name in branch):
                    self.legs[side] = tuple(name_to_index[name] for name in branch)

    def hip_height(self, world):
        if self.legs:
            return float(np.mean([world[leg[0]][1,3] for leg in self.legs.values()]))
        if self.hips is not None:
            return float(world[self.hips][1,3])
        raise ValueError("Skin requires legs or hips bone to evaluate hip height")

    def rows(self,index,width,dtype="<f4"):
        return accessor_rows(self.doc,self.binary,index,width,dtype)

    def tracks(self,clip):
        animation = self.doc["animations"][clip]
        kind = {"translation":(0,3),"rotation":(1,4),"scale":(2,3)}
        for channel in animation["channels"]:
            target = channel["target"]
            if target["path"] not in kind:
                continue
            slot, width = kind[target["path"]]
            sample = animation["samplers"][channel["sampler"]]
            if sample.get("interpolation","LINEAR") != "LINEAR":
                raise ValueError("Contact baking requires linear sampled TRS")
            times = self.rows(sample["input"],1).ravel()
            values = self.rows(sample["output"],width)
            yield target["node"], slot, times, values

    def local_pose(self,tracks,at):
        local = [list(row) for row in self.rest]
        for index,slot,times,values in tracks:
            key = min(len(times)-2,max(0,np.searchsorted(times,at,side="right")-1))
            if len(times)==1 or at >= times[-1]:
                value = values[-1]
            elif at <= times[0]:
                value = values[0]
            else:
                start, end = values[key:key+2]
                part = (at-times[key])/(times[key+1]-times[key])
                if slot == 1 and np.dot(start,end) < 0:
                    end = -end
                value = (1-part)*start+part*end
            local[index][slot] = unit(value) if slot==1 else value
        return local

    def vertex_maps(self,world):
        skeleton = np.asarray(world)[self.joints] @ self.bind
        return np.einsum("ij,ijkl->ikl",self.weights,skeleton[self.slots])

    def vertices(self,world,deformation=None):
        position = self.position.copy()
        if deformation is not None:
            position[:,:3] += deformation
        return np.einsum("ijk,ik->ij",self.vertex_maps(world),position)[:,:3]


def _place_leg(skin, local, world, chain, goal, pitch):
    thigh, calf, foot = chain
    hip, knee, ankle = (world[index][:3, 3] for index in chain)
    corrected_knee = knee_for_target(hip, knee, ankle, goal)
    thigh_rotation = align(knee - hip, corrected_knee - hip) @ rotation(world[thigh])
    shin_rotation = align(ankle - knee, goal - corrected_knee) @ rotation(world[calf])
    foot_rotation = pitch @ rotation(world[foot])
    local[thigh][1] = quaternion(rotation(world[skin.parents[thigh]]).T @ thigh_rotation)
    local[calf][1] = quaternion(thigh_rotation.T @ shin_rotation)
    local[foot][1] = quaternion(shin_rotation.T @ foot_rotation)


def plant(skin, local, groups, surface, weight):
    """Return authored-length local rotations and the support motion."""
    world = world_matrices(local, skin.parents)
    if weight <= 0:
        return local, world
    vertices = skin.vertices(world)
    for side, chain in skin.legs.items():
        ankle = world[chain[2]][:3, 3]
        toe, heel = (vertices[groups[side.lower() + "-" + part]] for part in ("toe", "heel"))
        goal, pitch = sole_goal(ankle, toe, heel, surface, weight)
        _place_leg(skin, local, world, chain, goal, pitch)
    return local, world_matrices(local, skin.parents)


def clear_sole_penetration(skin, local, groups, surface, clearance=0.001):
    """Lift each supported sole independently while preserving authored foot rotation."""
    world = world_matrices(local, skin.parents)
    vertices = skin.vertices(world)
    for side, chain in skin.legs.items():
        toe, heel = (vertices[groups[side.lower() + "-" + part], 1] for part in ("toe", "heel"))
        rise = surface + clearance - min(toe.min(), heel.min())
        if rise > 1e-7:
            ankle = world[chain[2]][:3, 3]
            _place_leg(skin, local, world, chain, ankle + rise * UP, np.eye(3))
    return local, world_matrices(local, skin.parents)


def _skin_hip_height(skin, world):
    if hasattr(skin, "hip_height"):
        return skin.hip_height(world)
    return float(np.mean([world[leg[0]][1,3] for leg in skin.legs.values()]))


def project_fabric(skin, poses, seat_triangles, margin, existing=None):
    """Resolve the seated fabric envelope in bind space."""
    lift = np.zeros(len(skin.position))
    lift_direction = np.zeros((len(lift),3))
    for world, chair_model in poses:
        vertices = skin.vertices(world, existing)
        hip_height = _skin_hip_height(skin, world)
        surface = (hip_height-.06,hip_height+.04)
        heights = vertical_heights(seat_triangles,chair_model.T.ravel(),vertices,surface)
        need = np.asarray([max(0,height+margin-p[1]) if height is not None and p[1]>hip_height-.15 else 0
                           for p,height in zip(vertices,heights,strict=True)],dtype=float)
        # A surface can cross a garment face whose corner projections miss the seat.
        faces = vertices[skin.triangles]
        chair = seat_triangles@chair_model[:3,:3].T+chair_model[:3,3]
        low, high = chair.min(axis=(0,1)), chair.max(axis=(0,1))
        low[1], high[1] = hip_height-.15,surface[1]
        overlap = ((faces.max(axis=1)>=low)&(faces.min(axis=1)<=high)).all(axis=1)
        selected = skin.triangles[overlap]
        faces = faces[overlap]
        for centers in (faces.mean(axis=1), *((faces[:,i]+faces[:,j])*.5 for i,j in ((0,1),(1,2),(2,0)))):
            heights = vertical_heights(seat_triangles,chair_model.T.ravel(),centers,surface)
            pressure = np.asarray([max(0,height+margin-p[1]) if height is not None and p[1]>hip_height-.15 else 0
                                   for p,height in zip(centers,heights,strict=True)],dtype=float)
            if len(pressure):
                relief = np.minimum(pressure[:,None], np.maximum(0,surface[1]+margin-faces[:,:,1]))
                np.maximum.at(need,selected.ravel(),relief.ravel())
        strongest = np.flatnonzero(need>lift)
        if len(strongest):
            linear = skin.vertex_maps(world)[strongest,:3,:3]
            shift = need[strongest,None]*UP
            lift_direction[strongest] = np.linalg.solve(linear,shift[:,:,None])[:,:,0]
            lift[strongest] = need[strongest]
    if not np.isfinite(lift_direction).all() or lift.max() > .17:
        raise ValueError(f"Seated fabric correction exceeds its contact envelope: {lift.max():.4f} m")
    return lift_direction


def smooth_fabric(skin, world, delta, *, slope=1.1, spread_steps=3):
    """Spread the relief across adjacent faces while retaining contact constraints."""
    points=skin.vertices(world)
    linear=skin.vertex_maps(world)[:,:3,:3]
    y=np.einsum("ij,ij->i",linear[:,1],delta)
    edges=np.vstack([skin.triangles[:,[i,j]] for i,j in ((0,1),(1,2),(2,0),(1,0),(2,1),(0,2))])
    first,second=edges.T
    cost=slope*np.linalg.norm(points[first]-points[second],axis=1)
    distributed=y.copy()
    for _ in range(spread_steps):
        np.maximum.at(distributed,second,distributed[first]-cost)
    extra=np.maximum(0,distributed-y)
    affected=np.flatnonzero(extra>1e-7)
    result=delta.copy()
    if len(affected):
        rise=extra[affected,None]*UP
        result[affected]+=np.linalg.solve(linear[affected],rise[:,:,None])[:,:,0]
    return result


def fabric_normals(skin, delta):
    """Transport the authored mesh normals through the corrective shape."""
    def normals(points):
        faces=points[skin.triangles]
        area=np.cross(faces[:,1]-faces[:,0],faces[:,2]-faces[:,0])
        value=np.zeros_like(points)
        for corner in skin.triangles.T:
            np.add.at(value,corner,area)
        return value

    p=skin.position[:,:3]
    before,after=normals(p),normals(p+delta)
    initial=skin.rows(skin.primitive["attributes"]["NORMAL"],3)
    change=np.zeros_like(p)
    usable=(np.linalg.norm(before,axis=1)>1e-9)&(np.linalg.norm(after,axis=1)>1e-9)
    affected=np.flatnonzero(usable&(np.linalg.norm(after-before,axis=1)>1e-8))
    for index in affected:
        change[index]=align(before[index],after[index])@initial[index]-initial[index]
    return change


def crossing_mask(edges, faces):
    """Test each pair for an edge of the first triangle crossing the second."""
    ray = np.roll(edges,-1,axis=1)-edges
    x, y, z = faces.transpose(1,0,2)
    a, b = y-x, z-x
    p = np.cross(ray,b[:,None,:])
    det = np.einsum("ijk,ik->ij",p,a)
    valid = np.abs(det)>1e-10
    k = edges-x[:,None,:]
    q = np.cross(k,a[:,None,:])
    inverse = np.divide(1,det,out=np.zeros_like(det),where=valid)
    u = np.einsum("ijk,ijk->ij",p,k)*inverse
    v = np.einsum("ijk,ijk->ij",ray,q)*inverse
    t = np.einsum("ijk,ik->ij",q,b)*inverse
    valid &= (u>=0)&(v>=0)&(u+v<=1)&(t>1e-6)&(t<1-1e-6)
    return valid.any(axis=1)


def crossing_faces(first, second):
    """Find transversal triangle pairs, at tolerance 1 micrometre."""
    if not len(first) or not len(second):
        return []
    low, high = second.min(axis=1), second.max(axis=1)
    pairs = []

    for index,tri in enumerate(first):
        candidates=np.flatnonzero(((high>=tri.min(axis=0))&(low<=tri.max(axis=0))).all(axis=1))
        if len(candidates):
            faces=second[candidates]
            repeated=np.broadcast_to(tri,faces.shape)
            hits=crossing_mask(repeated,faces)|crossing_mask(faces,repeated)
            pairs.extend((index,int(target)) for target in candidates[hits])
    return pairs


def triangles_cross(first, second):
    return len(crossing_faces(first,second))


def resolve_fabric_crossings(skin, poses, seat_triangles, displacement):
    """Clear transverse face pairs left around the edge of the seat."""
    delta=displacement.copy()
    for _ in range(4):
        relief=np.zeros(len(delta))
        step=np.zeros_like(delta)
        for world,model in poses:
            vertices=skin.vertices(world,delta)
            hip=_skin_hip_height(skin, world)
            chair=seat_triangles@model[:3,:3].T+model[:3,3]
            y=chair[:,:,1]
            chair=chair[(y.min(axis=1)>=hip-.14)&(y.max(axis=1)<=hip+.06)]
            pairs=crossing_faces(vertices[skin.triangles],chair)
            if not pairs:
                continue
            first,second=np.asarray(pairs).T
            garment=skin.triangles[first]
            top=chair[second,:,1].max(axis=1)+.006
            need=np.maximum(0,top[:,None]-vertices[garment,1])
            requested=np.zeros(len(delta))
            np.maximum.at(requested,garment.ravel(),need.ravel())
            strongest=np.flatnonzero(requested>relief)
            if len(strongest):
                linear=skin.vertex_maps(world)[strongest,:3,:3]
                rise=requested[strongest,None]*UP
                step[strongest]=np.linalg.solve(linear,rise[:,:,None])[:,:,0]
                relief[strongest]=requested[strongest]
        if not np.any(relief>1e-6):
            break
        delta+=step
    if np.linalg.norm(delta,axis=1).max()>.23:
        raise ValueError("Garment edge correction exceeds the seated surface envelope")
    return delta


def add_values(document,binary,values,accessor_type):
    values = np.asarray(values,dtype="<f4")
    return add_accessor(document,binary,values.tobytes(),len(values),accessor_type,5126)


def change_track(document,binary,clip,node,path,times,values,accessor_type):
    animation = document["animations"][clip]
    channels = animation["channels"]
    old = next((channel for channel in channels if channel["target"]=={"node":node,"path":path}),None)
    sampler = {"input":times,"output":add_values(document,binary,values,accessor_type),"interpolation":"LINEAR"}
    if old is None:
        animation["channels"].append({"sampler":len(animation["samplers"]),"target":{"node":node,"path":path}})
        animation["samplers"].append(sampler)
    elif sum(channel["sampler"]==old["sampler"] for channel in channels)==1:
        animation["samplers"][old["sampler"]] = sampler
    else:
        old["sampler"] = len(animation["samplers"])
        animation["samplers"].append(sampler)


def bake_rotations(skin,binary,clip,times,rotations):
    input_id = add_values(skin.doc,binary,times,"SCALAR")
    skin.doc["accessors"][input_id].update(min=[float(times[0])],max=[float(times[-1])])
    for node,values in rotations.items():
        change_track(skin.doc,binary,clip,node,"rotation",input_id,continuous_quaternions(values),"VEC4")
    return input_id

def resolve_backrest_crossings(skin, poses, seat_triangles, displacement, clearance=0.008):
    """Clear garment faces penetrating the chair backrest along chair-local forward (-Z)."""
    delta = displacement.copy()
    for _ in range(6):
        push = np.zeros(len(delta))
        step = np.zeros_like(delta)
        for world, model in poses:
            vertices = skin.vertices(world, delta)
            hip = _skin_hip_height(skin, world)
            rot = model[:3, :3]
            chair_local_cent = seat_triangles.mean(axis=1)
            back_mask = (chair_local_cent[:, 2] >= 0.04) & (chair_local_cent[:, 1] >= hip - 0.04)
            if not np.any(back_mask):
                continue
            back_local = seat_triangles[back_mask]
            back_world = back_local @ rot.T + model[:3, 3]
            pairs = crossing_faces(vertices[skin.triangles], back_world)
            if not pairs:
                continue
            first, second = np.asarray(pairs).T
            garment = skin.triangles[first]
            # Chair backrest faces forward along chair-local -Z.
            forward_world = rot @ np.array([0.0, 0.0, -1.0])
            verts_local_z = (vertices - model[:3, 3]) @ (rot @ np.array([0.0, 0.0, 1.0]))
            front_z = back_local[second, :, 2].min(axis=1) - clearance
            need = np.maximum(0.0, verts_local_z[garment] - front_z[:, None])
            requested = np.zeros(len(delta))
            np.maximum.at(requested, garment.ravel(), need.ravel())
            strongest = np.flatnonzero(requested > push)
            if len(strongest):
                linear = skin.vertex_maps(world)[strongest, :3, :3]
                shift = requested[strongest, None] * forward_world[None, :]
                step[strongest] = np.linalg.solve(linear, shift[:, :, None])[:, :, 0]
                push[strongest] = requested[strongest]
        if not np.any(push > 1e-6):
            break
        delta += step
    if np.linalg.norm(delta, axis=1).max() > 0.25:
        raise ValueError("Garment backrest correction exceeds the seated surface envelope")
    return delta


def resolve_armrest_crossings(skin, poses, armrests, clearance):
    """Lift garment faces over chair-local armrests across the supplied pose samples."""
    delta = np.zeros((len(skin.position), 3))
    reference_world = poses[len(poses) // 2][0]
    for _ in range(10):
        strongest = np.zeros(len(delta))
        step = np.zeros_like(delta)
        for world, model, base in poses:
            orientation = model[:3, :3]
            points = (skin.vertices(world, base + delta) - model[:3, 3]) @ orientation
            pairs = crossing_faces(points[skin.triangles], armrests)
            if not pairs:
                continue
            garment, obstacle = np.asarray(pairs).T
            corners = skin.triangles[garment]
            height = armrests[obstacle, :, 1].max(axis=1) + clearance
            lift = np.maximum(0, height[:, None] - points[corners, 1])
            required = np.zeros(len(delta))
            np.maximum.at(required, corners.ravel(), lift.ravel())
            affected = np.flatnonzero(required > strongest)
            if len(affected):
                up = orientation @ UP
                linear = skin.vertex_maps(world)[affected, :3, :3]
                step[affected] = np.linalg.solve(linear, (required[affected, None] * up)[:, :, None])[:, :, 0]
                strongest[affected] = required[affected]
        if not np.any(strongest > 1e-6):
            break
        delta = smooth_fabric(skin, reference_world, delta + step, slope=.58, spread_steps=7)
    if np.linalg.norm(delta, axis=1).max() > .18:
        raise ValueError("Garment correction exceeds the armrest contact envelope")
    return delta


def seated_phase_weights(hips_heights, rest_height, rise_start=0.025, rise_end=0.095):
    """Compute smooth [0, 1] seated contact weight from pelvis elevation above seated rest."""
    h = np.asarray(hips_heights, dtype=float)
    span = max(rise_end - rise_start, 1e-5)
    t = np.clip((rise_end - (h - rest_height)) / span, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def align_chair_yaw_to_pelvis(chair_rotations, hips_delta_yaws_rad, seated_weights, max_blend_error_rad=0.6):
    """Phase-lock chair Y-rotation to seated pelvis yaw so swivel lag stays below 1 degree."""
    q = np.asarray(chair_rotations, dtype=float).copy()
    w = np.asarray(seated_weights, dtype=float)
    hyaw = np.asarray(hips_delta_yaws_rad, dtype=float)
    cyaw = 2.0 * np.arctan2(q[:, 1], q[:, 3])
    out = np.zeros_like(q)
    for i in range(len(q)):
        diff = ((hyaw[i] - cyaw[i] + pi) % (2.0 * pi)) - pi
        blend = float(w[i]) if abs(diff) <= max_blend_error_rad else 0.0
        target_yaw = cyaw[i] + diff * blend
        out[i] = [0.0, sin(0.5 * target_yaw), 0.0, cos(0.5 * target_yaw)]
    return continuous_quaternions(out)


def evaluate_unity_curve(keyframes, time_value, width):
    """Evaluate a Unity Hermite curve while guarding non-finite slopes."""
    if not keyframes:
        return np.zeros(width, dtype=float)
    if len(keyframes) == 1 or time_value <= keyframes[0]["time"]:
        val = keyframes[0]["value"]
        return np.asarray([val[k] for k in ("x", "y", "z", "w")[:width]], dtype=float)
    if time_value >= keyframes[-1]["time"]:
        val = keyframes[-1]["value"]
        return np.asarray([val[k] for k in ("x", "y", "z", "w")[:width]], dtype=float)
    keys = ("x", "y", "z", "w")[:width]
    lo, hi = 0, len(keyframes) - 1
    while lo + 1 < hi:
        mid = (lo + hi) // 2
        if keyframes[mid]["time"] <= time_value:
            lo = mid
        else:
            hi = mid
    k0, k1 = keyframes[lo], keyframes[hi]
    dt = float(k1["time"] - k0["time"])
    if dt <= 1e-9:
        return np.asarray([k0["value"][c] for c in keys], dtype=float)
    t = (time_value - k0["time"]) / dt
    t2, t3 = t * t, t * t * t
    h00 = 2.0 * t3 - 3.0 * t2 + 1.0
    h10 = t3 - 2.0 * t2 + t
    h01 = -2.0 * t3 + 3.0 * t2
    h11 = t3 - t2
    out = np.zeros(width, dtype=float)
    for idx, c in enumerate(keys):
        p0 = float(k0["value"][c])
        p1 = float(k1["value"][c])
        m0 = float(k0.get("outSlope", {}).get(c, 0.0))
        m1 = float(k1.get("inSlope", {}).get(c, 0.0))
        if not np.isfinite(m0) or not np.isfinite(m1):
            out[idx] = p0 if abs(p1 - p0) <= 1e-7 else (1.0 - t) * p0 + t * p1
        else:
            out[idx] = h00 * p0 + h10 * dt * m0 + h01 * p1 + h11 * dt * m1
    return out


def add_fabric_targets(skin, binary, targets, replace=False):
    if not replace and (skin.primitive.get("targets") or any(
            c["target"]["path"]=="weights" for a in skin.doc["animations"] for c in a["channels"])):
        raise ValueError("Contact targets require a garment with no existing morphs")
    if replace:
        for animation in skin.doc.get("animations", []):
            animation["channels"] = [c for c in animation["channels"] if c["target"]["path"] != "weights"]
    skin.mesh["weights"] = [0.0]*len(targets)
    skin.mesh.setdefault("extras",{})["targetNames"] = list(targets)
    skin.primitive["targets"] = [
        {"POSITION":add_values(skin.doc,binary,delta,"VEC3"),
         "NORMAL":add_values(skin.doc,binary,fabric_normals(skin,delta),"VEC3")}
        for delta in targets.values()
    ]
