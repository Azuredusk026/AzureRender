"""Bind an authored rigid prop to a bone in an existing animated actor."""

from copy import deepcopy

import numpy as np

from tools.npr_room.skinned_mesh_export import add_accessor


def skin_held_prop(actor, actor_data, mesh, mesh_data, joint_name, local):
    """Keep the original mesh and clock and apply the authored joint-local transform."""
    if len(mesh["meshes"])!=1 or mesh.get("skins") or mesh.get("animations"):
        raise ValueError("Expected a single unchanged rigid mesh")
    if (local.shape!=(4,4) or not np.isfinite(local).all()
            or not np.allclose(local[3],(0,0,0,1)) or abs(np.linalg.det(local[:3,:3]))<1e-8):
        raise ValueError("Expected a nonsingular joint-local transform")
    result = deepcopy(mesh)
    binary = bytearray(mesh_data)
    nodes = deepcopy(actor["nodes"])
    joint, = (index for index,node in enumerate(nodes) if node.get("name")==joint_name)
    for node in nodes:
        for key in ("mesh","skin","weights"):
            node.pop(key,None)
    result["nodes"] = nodes
    result["scenes"] = deepcopy(actor["scenes"])
    result["scene"] = actor.get("scene",0)
    result["scenes"][result["scene"]]["nodes"].append(len(nodes))
    nodes.append({"name":"Held prop mesh","mesh":0,"skin":0})
    for primitive in result["meshes"][0]["primitives"]:
        if primitive.get("targets"):
            raise ValueError("Expected rigid prop geometry without morph targets")
        fields=primitive["attributes"]
        count=result["accessors"][fields["POSITION"]]["count"]
        palette=np.zeros((count,4),dtype="u1")
        weights=np.zeros((count,4),dtype="<f4")
        weights[:,0]=1
        fields["JOINTS_0"]=add_accessor(result,binary,palette.tobytes(),count,"VEC4",5121,34962)
        fields["WEIGHTS_0"]=add_accessor(result,binary,weights.tobytes(),count,"VEC4",5126,34962)
    matrix=np.asarray(local.transpose(),dtype="<f4")
    inverse=add_accessor(result,binary,matrix.tobytes(),1,"MAT4",5126)
    result["skins"]=[{"joints":[joint],"inverseBindMatrices":inverse}]
    copied_views, copied_accessors = {}, {}

    def copy_key(index):
        if index in copied_accessors:
            return copied_accessors[index]
        data = deepcopy(actor["accessors"][index])
        if "sparse" in data:
            raise ValueError("Sparse animation attributes require an explicit importer")
        view_id=data["bufferView"]
        if view_id not in copied_views:
            view=deepcopy(actor["bufferViews"][view_id])
            if view.get("buffer",0)!=0:
                raise ValueError("Expected one mounted actor animation buffer")
            offset=view.get("byteOffset",0)
            count=view["byteLength"]
            payload=actor_data[offset:offset+count]
            if len(payload)!=count:
                raise ValueError("Truncated source animation stream")
            binary.extend(b"\0"*(-len(binary)%4))
            view["byteOffset"]=len(binary)
            binary.extend(payload)
            copied_views[view_id]=len(result["bufferViews"])
            result["bufferViews"].append(view)
        data["bufferView"]=copied_views[view_id]
        copied_accessors[index]=len(result["accessors"])
        result["accessors"].append(data)
        return copied_accessors[index]

    result["animations"]=deepcopy(actor["animations"])
    for animation in result["animations"]:
        if any(channel["target"]["path"]=="weights" for channel in animation["channels"]):
            raise ValueError("A rigid attachment needs a transform-only actor clock")
        for sampler in animation["samplers"]:
            sampler["input"]=copy_key(sampler["input"])
            sampler["output"]=copy_key(sampler["output"])
    result["buffers"][0]["byteLength"]=len(binary)
    return result,binary
