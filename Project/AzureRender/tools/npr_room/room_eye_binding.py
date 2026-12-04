"""Bind the existing Room eye surfaces to their source eye joints."""

import numpy as np
from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.skinned_mesh_export import add_accessor

DIRECTIONS = ("left", "right", "up", "down")
EYES = ("Character_LeftEye", "Character_RightEye")
HEAD = "Character_Head"


def named_node(document, name):
    result, = (i for i,node in enumerate(document["nodes"]) if node["name"] == name)
    return result


def accessor_rows(document, payload, index, width, dtype):
    entry = document["accessors"][index]
    view = document["bufferViews"][entry["bufferView"]]
    start = view.get("byteOffset", 0) + entry.get("byteOffset", 0)
    stride = view.get("byteStride", width * np.dtype(dtype).itemsize)
    return np.ndarray((entry["count"], width), dtype=dtype, buffer=payload, offset=start,
                      strides=(stride, np.dtype(dtype).itemsize))


def transform_matrix(node):
    x, y, z, w = node.get("rotation", (0, 0, 0, 1))
    norm = float(np.linalg.norm((x, y, z, w)))
    if "matrix" in node or abs(norm - 1) > 1e-5:
        raise ValueError("Expected the original eye joint TRS")
    x, y, z, w = (q / norm for q in (x, y, z, w))
    rotation = np.array([
        [1-2*y*y-2*z*z,2*x*y-2*z*w,2*x*z+2*y*w],
        [2*x*y+2*z*w,1-2*x*x-2*z*z,2*y*z-2*x*w],
        [2*x*z-2*y*w,2*y*z+2*x*w,1-2*x*x-2*y*y],
    ])
    value = np.eye(4)
    value[:3, :3] = rotation * np.array(node.get("scale", (1, 1, 1)))
    value[:3, 3] = node.get("translation", (0, 0, 0))
    if not np.isfinite(value).all():
        raise ValueError("Invalid source eye transform")
    return value


def bind_room_eyes(face, skeleton, output):
    d, payload = parse_glb(face)
    rig, _ = parse_glb(skeleton)
    model = d["nodes"][named_node(d, "Face")]
    skin = d["skins"][model["skin"]]
    head = named_node(d, HEAD)
    from_head = named_node(rig, HEAD)
    face_head = transform_matrix(d["nodes"][head])
    rig_head = transform_matrix(rig["nodes"][from_head])
    if not np.allclose(face_head, rig_head, atol=1e-7):
        raise ValueError("Room face and source eye skeleton use different head transforms")
    existing = {node["name"] for node in d["nodes"]}
    if any(name in existing or name + "2" in existing for name in EYES):
        raise ValueError("Expected the unbound Room face skeleton")
    mesh = d["meshes"][model["mesh"]]
    primitive, = mesh["primitives"]
    attributes = primitive["attributes"]
    names = mesh["extras"]["targetNames"]
    position = accessor_rows(d, payload, attributes["POSITION"], 3, "<f4")
    supports=[]
    for direction in DIRECTIONS:
        target = primitive["targets"][names.index("blendShape1.Eye_look_"+direction)]
        delta = accessor_rows(d, payload, target["POSITION"], 3, "<f4")
        supports.append(np.linalg.norm(delta,axis=1)>1e-7)
    selected=supports[0]
    if not selected.any() or not all(np.array_equal(selected,mask) for mask in supports[1:]):
        raise ValueError("Look shapes must identify the same eye vertices")
    index=primitive["indices"]
    index_type={5121:"u1",5123:"<u2",5125:"<u4"}[d["accessors"][index]["componentType"]]
    triangles = accessor_rows(d, payload, index, 1, index_type).reshape(-1, 3)
    marked=selected[triangles]
    if np.any(marked.any(axis=1)!=marked.all(axis=1)):
        raise ValueError("Eye selection crosses a face surface")
    anchors=np.where(selected)[0]
    head_slot=skin["joints"].index(head)
    weights = accessor_rows(d, payload, attributes["WEIGHTS_0"], 4, "<f4")
    joint_index=attributes["JOINTS_0"]
    joint_type={5121:"u1",5123:"<u2"}[d["accessors"][joint_index]["componentType"]]
    binary=bytearray(payload)
    slots = accessor_rows(d, binary, joint_index, 4, joint_type)
    lanes=np.argmax(weights[anchors],axis=1)
    if (not np.all(weights[anchors,lanes]==1) or np.count_nonzero(weights[anchors])!=len(anchors)
            or not np.all(slots[anchors,lanes]==head_slot)):
        raise ValueError("Eye vertices must have a single original head weight")
    binds = accessor_rows(d, payload, skin["inverseBindMatrices"], 16, "<f4")
    head_bind=binds[head_slot].reshape((4,4),order="F").astype(float)
    face_from_head=np.linalg.inv(head_bind)
    untouched = np.ones(len(position),dtype=bool)
    eye_shapes = []
    for name,target in zip(names,primitive["targets"],strict=True):
        delta = accessor_rows(d, payload, target["POSITION"], 3, "<f4")
        moved = np.linalg.norm(delta,axis=1)>1e-7
        untouched &= ~moved
        if np.any(moved & selected):
            eye_shapes.append(name)
    active_slot = np.argmax(weights,axis=1)
    control = np.flatnonzero(untouched & (weights[np.arange(len(weights)),active_slot]==1)
                            & (slots[np.arange(len(slots)),active_slot]==head_slot))
    if len(control)<2:
        raise ValueError("Expected a rigid reference surface outside the eye shapes")
    mounts=[]
    for name in EYES:
        joint=named_node(rig,name)
        tip=named_node(rig,name+"2")
        if joint not in rig["nodes"][from_head]["children"] or rig["nodes"][joint]["children"] != [tip]:
            raise ValueError("Original eye hierarchy differs")
        local = transform_matrix(rig["nodes"][joint])
        pivot=(face_from_head@local)[:3,3]
        mounts.append((joint,tip,local,pivot))
    pivots=np.array([row[3] for row in mounts])
    which=np.argmin(np.linalg.norm(position[:,None,:]-pivots[None,:,:],axis=2),axis=1)
    sides=which[triangles[marked.all(axis=1)]]
    if np.any(sides[:,0,None]!=sides) or set(which[anchors])!={0,1}:
        raise ValueError("An eye surface crosses the two source joints")
    new_rows=[]
    evidence={}
    rest_error=0
    for side,(joint,tip,local,pivot) in enumerate(mounts):
        name=EYES[side]
        first=len(d["nodes"])
        d["nodes"] += [{**rig["nodes"][joint],"children":[first+1]},dict(rig["nodes"][tip])]
        d["nodes"][head].setdefault("children",[]).append(first)
        palette=len(skin["joints"])
        if palette>np.iinfo(slots.dtype).max:
            raise ValueError("Eye joint does not fit the skin palette")
        skin["joints"].append(first)
        picked=which[anchors]==side
        vertices=anchors[picked]
        slots[vertices,lanes[picked]]=palette
        inverse=(np.linalg.inv(local)@head_bind).astype("<f4")
        new_rows.append(inverse.flatten(order="F"))
        positions=np.column_stack((position[vertices],np.ones(len(vertices))))
        difference=positions@(local@inverse-head_bind).T
        rest_error=max(rest_error,float(np.max(np.linalg.norm(difference,axis=1))))
        evidence[name]={"node":first,"tip":first+1,"pivot":pivot.tolist(),"vertices":vertices.tolist()}
    del slots
    payload_binds=np.concatenate((binds,np.array(new_rows))).astype("<f4").tobytes()
    skin["inverseBindMatrices"]=add_accessor(d,binary,payload_binds,len(skin["joints"]),"MAT4",5126)
    d["buffers"][0]["byteLength"]=len(binary)
    if rest_error>1e-6:
        raise ValueError("Eye binding changed the rest surface")
    write_glb(output,d,bytes(binary))
    return {"eyes": evidence, "neutralErrorMetres": rest_error, "vertices": len(position),
            "eyeShapeNames": eye_shapes, "controlVertexCount": len(control),
            "controls": control[::max(1, len(control)//12)][:12].tolist()}
