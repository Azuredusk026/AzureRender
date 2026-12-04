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
    def __init__(self, document, binary, legs):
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
        self.legs = {
            side: tuple(next(i for i,node in enumerate(nodes) if node["name"]==name) for name in branch)
            for side,branch in legs.items()
        }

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


def plant(skin, local, groups, surface, weight):
    """Return authored-length local rotations and the support motion."""
    world = world_matrices(local,skin.parents)
    if weight <= 0:
        return local, world
    vertices = skin.vertices(world)
    for side, chain in skin.legs.items():
        thigh, calf, foot = chain
        hip, knee, ankle = (world[index][:3,3] for index in chain)
        toe, heel = (vertices[groups[side.lower()+"-"+part]] for part in ("toe","heel"))
        goal, pitch = sole_goal(ankle,toe,heel,surface,weight)
        corrected_knee = knee_for_target(hip,knee,ankle,goal)
        thigh_rotation = align(knee-hip,corrected_knee-hip) @ rotation(world[thigh])
        shin_rotation = align(ankle-knee,goal-corrected_knee) @ rotation(world[calf])
        foot_rotation = pitch @ rotation(world[foot])
        local[thigh][1] = quaternion(rotation(world[skin.parents[thigh]]).T @ thigh_rotation)
        local[calf][1] = quaternion(thigh_rotation.T @ shin_rotation)
        local[foot][1] = quaternion(shin_rotation.T @ foot_rotation)
    return local, world_matrices(local,skin.parents)


def project_fabric(skin, poses, seat_triangles, margin, existing=None):
    """Resolve the seated fabric envelope in bind space."""
    lift = np.zeros(len(skin.position))
    lift_direction = np.zeros((len(lift),3))
    for world, chair_model in poses:
        vertices = skin.vertices(world, existing)
        hip_height = np.mean([world[leg[0]][1,3] for leg in skin.legs.values()])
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


def smooth_fabric(skin, world, delta):
    """Spread the relief across adjacent faces while retaining contact constraints."""
    points=skin.vertices(world)
    linear=skin.vertex_maps(world)[:,:3,:3]
    y=np.einsum("ij,ij->i",linear[:,1],delta)
    edges=np.vstack([skin.triangles[:,[i,j]] for i,j in ((0,1),(1,2),(2,0),(1,0),(2,1),(0,2))])
    first,second=edges.T
    cost=1.1*np.linalg.norm(points[first]-points[second],axis=1)
    distributed=y.copy()
    for _ in range(3):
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


def crossing_faces(first, second):
    """Find transversal triangle pairs, at tolerance 1 micrometre."""
    if not len(first) or not len(second):
        return []
    low, high = second.min(axis=1), second.max(axis=1)
    pairs = []

    def crosses(edges, faces):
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

    for index,tri in enumerate(first):
        candidates=np.flatnonzero(((high>=tri.min(axis=0))&(low<=tri.max(axis=0))).all(axis=1))
        if len(candidates):
            faces=second[candidates]
            repeated=np.broadcast_to(tri,faces.shape)
            hits=crosses(repeated,faces)|crosses(faces,repeated)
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
            hip=np.mean([world[leg[0]][1,3] for leg in skin.legs.values()])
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

def add_fabric_targets(skin, binary, targets):
    if skin.primitive.get("targets") or any(
            c["target"]["path"]=="weights" for a in skin.doc["animations"] for c in a["channels"]):
        raise ValueError("Contact targets require a garment with no existing morphs")
    skin.mesh["weights"] = [0.0]*len(targets)
    skin.mesh.setdefault("extras",{})["targetNames"] = list(targets)
    skin.primitive["targets"] = [
        {"POSITION":add_values(skin.doc,binary,delta,"VEC3"),
         "NORMAL":add_values(skin.doc,binary,fabric_normals(skin,delta),"VEC3")}
        for delta in targets.values()
    ]
