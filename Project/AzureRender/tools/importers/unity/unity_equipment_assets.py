"""Compile source mesh and texture substitutions without modifying the base material."""
from __future__ import annotations

from copy import deepcopy
import hashlib
import json
import uuid

from unity_material import ensure_material, sidecar, texture_source
from unity_mesh import Model, mesh
from unity_source import external, local, write_json
from unity_surface_refresh import queue_variant_image
from unity_texture_sampling import image_key, image_registry, source_sampling


def read(path):
    return json.loads(path.read_bytes())


def _id(kind, name):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, f"unity:{kind}:{name}"))


def _ref(ref):
    return ref["guid"] + ":" + local(ref)


def material_key(reference):
    return _id("material", _ref(reference))


def variant_image(compiler, ref):
    """Resolve a material substitution with the same sampler identity as its renderer."""
    raw = texture_source(compiler.project, ref)
    if raw.startswith(b"\x89PNG\r\n\x1a\n"):
        suffix = ".png"
    elif raw.startswith(b"\xff\xd8"):
        suffix = ".jpg"
    else:
        raise ValueError("Equipment texture requires PNG or JPEG")
    sampling = source_sampling(compiler.project, ref)
    name, digest = image_key(hashlib.sha256(raw).hexdigest(), suffix, sampling, image_registry(compiler))
    identity = _id("image", digest)
    queue_variant_image(compiler, name, identity, raw)
    return identity, digest


def placeholder(index):
    return {"name": "unity-slot-" + str(index), "extras": {"azureSlotId": "unity-slot-" + str(index)}}


def assign_image(doc, data, key, asset):
    textures = doc["surface"].setdefault("textures", [])
    images = doc["textures"]
    if key in data:
        index = data[key]["index"]
        source = str(textures[index]["source"])
        if images[source]["asset"] == asset:
            return False
        # A material can share a single source across normal, colour and emission.
        # Only replace a slot in place if nothing else depends on it.
        shared = sum(t["source"] == int(source) for t in textures) > 1
        material = doc["surface"]["materials"][0]
        refs = [field["index"] for owner in (material, material.get("pbrMetallicRoughness", {}))
                for field in owner.values() if isinstance(field, dict) and "index" in field]
        if not shared and refs.count(index) == 1:
            images[source]["asset"] = asset
            return True
    slot = max(map(int, images), default=-1) + 1
    images[str(slot)] = {"asset": asset, "usage": "linear"}
    data[key] = {"index": len(textures)}
    textures.append({"source": slot})
    return True


class SurfaceLibrary:
    def __init__(self, compiler):
        self.compiler = compiler
        self.root = compiler.output
        self.materials, self.images, self.geometry = {}, {}, {}
        self.casting = {}

    def image(self, ref):
        key = _ref(ref)
        if key not in self.images:
            self.images[key], _ = variant_image(self.compiler, ref)
        return self.images[key]

    def material(self, values, track=None):
        ref = values["Material"]
        identity = material_key(ref)
        main = self.image(values["MainTex"])
        emission = values.get("EmissionTex")
        extra = self.image(emission) if local(emission) != "0" else ""
        key = identity, main, extra
        if track:
            key += (json.dumps(track, sort_keys=True, allow_nan=False, separators=(",", ":")),)
        if key in self.materials:
            return self.materials[key]
        doc = read(ensure_material(self.compiler, ref, identity))
        surface = doc["surface"]["materials"][0]
        changed = assign_image(doc, surface["pbrMetallicRoughness"], "baseColorTexture", main)
        if extra:
            changed |= assign_image(doc, surface, "emissiveTexture", extra)
        if track:
            from unity_emission_animation import apply_track
            changed |= apply_track(surface, track)
        if changed:
            identity = _id("skin", ":".join(key))
            path = self.root / ("material-" + identity + ".azurematerial")
            write_json(path, doc)
            sidecar(path, identity)
        self.materials[key] = identity
        return identity

    def model(self, reference):
        identity = _ref(reference)
        if identity not in self.geometry:
            shape = external(self.compiler.project, reference, "Mesh")
            def warn(field, why):
                self.compiler.project.warning(shape, field, why)
            model = Model()
            mesh(model, shape, [0], warn)
            if len(model.data["meshes"][0]["primitives"]) != 1:
                raise ValueError("A single-surface equipment part must have one submesh")
            model.data["materials"] = [placeholder(0)]
            model.data["nodes"] = [{"name": shape.data["m_Name"], "mesh": 0}]
            self.geometry[identity] = model.finish()
        return self.geometry[identity]

    def publish_static(self, reference, source):
        # Mesh replacements inherit the renderer, not the donor geometry's default.
        if source not in self.casting:
            path = (self.root / source).resolve()
            if path.parent != self.root.resolve() or path.suffix != ".gltf" or path.name != source:
                raise ValueError("Expected a local equipment source mesh")
            flags = {p.get("extras", {}).get("azureCastShadows", True)
                     for m in read(path)["meshes"] for p in m["primitives"]}
            if len(flags) != 1 or type(next(iter(flags))) is not bool:
                raise ValueError("Ambiguous equipment shadow casting")
            self.casting[source] = flags.pop()
        cast = self.casting[source]
        key = "equipment-" + _id("mesh", _ref(reference) + ("" if cast else ":no-shadow"))
        path = self.root / (key + ".gltf")
        model = self.model(reference)
        if not cast:
            model = deepcopy(model)
            for mesh in model["meshes"]:
                for primitive in mesh["primitives"]:
                    primitive.setdefault("extras", {})["azureCastShadows"] = False
        write_json(path, model)
        return {"id": key, "asset": "assets:/" + path.name}


def copy_shape(rig, model, material, cast=True):
    """Append a rigid Mesh once, reusing the rig's existing material slot."""
    data = deepcopy(model["meshes"][0])
    offsets = {name: len(rig[name]) for name in ("buffers", "bufferViews", "accessors")}
    rig["buffers"].extend(model["buffers"])
    for view in model["bufferViews"]:
        rig["bufferViews"].append(dict(view, buffer=view["buffer"] + offsets["buffers"]))
    for accessor in model["accessors"]:
        rig["accessors"].append(dict(accessor, bufferView=accessor["bufferView"] + offsets["bufferViews"]))
    for prim in data["primitives"]:
        if "WEIGHTS_0" in prim["attributes"] or "JOINTS_0" in prim["attributes"]:
            raise ValueError("A rigid mesh replacement cannot change a skin palette")
        prim["indices"] += offsets["accessors"]
        for attrs in [prim["attributes"], *prim.get("targets", [])]:
            for name in attrs:
                attrs[name] += offsets["accessors"]
        prim["material"] = material
        if not cast:
            prim.setdefault("extras", {})["azureCastShadows"] = False
    rig["meshes"].append(data)
    return len(rig["meshes"])-1
