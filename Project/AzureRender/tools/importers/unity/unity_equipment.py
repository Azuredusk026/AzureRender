"""Assemble a reusable equipment catalog from changer references and scene nodes."""
from __future__ import annotations

from collections import defaultdict
from copy import deepcopy

from unity_equipment_assets import SurfaceLibrary, copy_shape, placeholder, read
from unity_equipment_layers import compile_switches
from unity_equipment_source import collect
from unity_rig_choices import mount_surface
from unity_source import local


def _data(row):
    return row["components"]["azure.renderable"]["data"]


def _one(values, label):
    values = list(values)
    if len(values) != 1:
        raise ValueError("Expected one " + label)
    return values[0]


def reset_levels(levels):
    """Discard only owned derivatives. Full sources stay reusable on the next import."""
    for level in levels:
        old = level.pop("unityEquipment", {})
        originals = old.get("visibility", {})
        owned = set(old.get("resources", []))
        level["nodes"] = [row for row in level["nodes"] if "unityEquipmentSource" not in row
                          and "unitySkinSource" not in row]
        level["resources"] = [r for r in level["resources"] if r["id"] not in owned]
        for node in level["nodes"]:
            if node["id"] in originals:
                _data(node)["visible"] = originals[node["id"]]
            if node["id"] in old.get("materials", {}):
                node["materialSlots"].update(old["materials"][node["id"]])


class EquipmentRig:
    def __init__(self, patch, library):
        self.patch, self.lib = patch, library
        self.model = patch["model"]
        self.sources, self.shapes, self.placements = {}, {}, {}
        self.axes = {}

    def place(self, joint, reference, material):
        """Keep the animated transform. Alternatives become identity children under it."""
        model = self.model
        target = model["nodes"][joint]
        ref = (reference["guid"], local(reference)) if reference else None
        identity = joint, ref, material
        if identity in self.placements:
            return self.placements[identity]
        if joint not in self.sources:
            if any(c["target"].get("node") == joint and c["target"]["path"] == "weights"
                   for clip in model.get("animations", []) for c in clip["channels"]):
                raise ValueError("Equipment replacement would invalidate animated shape weights")
            self.sources[joint] = {k: target.pop(k) for k in ("mesh", "skin", "weights") if k in target}
            target.get("extensions", {}).pop("AZURE_node_opacity", None)
            if not target.get("extensions"):
                target.pop("extensions", None)
        source = self.sources[joint]
        base = source["mesh"]
        if ref:
            if "skin" in source:
                raise ValueError("A mesh swap needs the original skin palette")
            original = _one(model["meshes"][base]["primitives"], "equipment primitive")
            cast = original.get("extras", {}).get("azureCastShadows", True)
            variant = ref, original["material"], cast
            if variant not in self.shapes:
                self.shapes[variant] = copy_shape(model, self.lib.model(reference), original["material"], cast)
            base = self.shapes[variant]
        shape = base
        if material:
            index = len(model["materials"])
            model["materials"].append(placeholder(index))
            self.patch["slots"]["unity-slot-" + str(index)] = material
            mesh = deepcopy(model["meshes"][base])
            _one(mesh["primitives"], "equipment primitive")["material"] = index
            shape = len(model["meshes"])
            model["meshes"].append(mesh)
        name = target["name"] + "_Surface_" + str(len(self.placements))
        leaf = {"mesh": shape, "name": name}
        if "skin" in source:
            leaf["skin"] = source["skin"]
        if "weights" in source and not ref:
            leaf["weights"] = source["weights"]
        child = len(model["nodes"])
        model["nodes"].append(leaf)
        target.setdefault("children", []).append(child)
        self.placements[identity] = child
        return child

    def add(self, group, position, joint, carry):
        slot = group["slot"]
        axis = self.axes.setdefault(slot, {"slot": slot, "initial": 0 if carry else group["initial"],
                                          "choices": [[] for _ in range(len(group["keys"]) + 1)]})
        axis["choices"][position].append(joint)
        if carry:
            group["carry"] = True

    def commit(self, host, *, visibility_sets=False):
        batches = [list(self.axes.values())]
        if visibility_sets:
            # A glTF clip may have only one weights channel per node. Distinct
            # targets on a shared mesh use separate masked override layers.
            batches = [[]]
            targets, occupied = defaultdict(set), set()
            for axis in self.axes.values():
                members = set().union(*axis["choices"])
                if members & occupied:
                    raise ValueError("A surface cannot belong to multiple equipment axes")
                occupied.update(members)
                depth = 0
                if shape := axis.get("shape"):
                    owned = targets[shape["node"]]
                    if shape["target"] in owned:
                        raise ValueError("Duplicate equipment morph target")
                    depth = len(owned)
                    owned.add(shape["target"])
                    if depth == len(batches):
                        batches.append([])
                batches[depth].append(axis)
        layers = []
        for batch in batches:
            layers.extend(compile_switches(self.model, self.patch["graph"], batch, visibility_sets=visibility_sets))
        return [dict(layer, node=host) for layer in layers]


def _groups(master, preview):
    skins = defaultdict(list)
    for row in master["skins"]:
        skins[row["slot"]].append(row)
    result = {}
    pending = set(preview)
    for slot in master["slots"]:
        number = slot["id"]
        keys = [s["key"] for s in skins[number]]
        previews = [key for key in keys if key in pending]
        if len(previews) > 1:
            raise ValueError("Ambiguous preview for equipment slot")
        pending.difference_update(previews)
        start = previews[0] if previews else slot.get("initial")
        result[number] = {"slot": number, "keys": keys, "initial": 1 + keys.index(start) if start else 0,
                          "optional": not slot.get("initial"), "static": [], "nodes": [[] for _ in keys]}
    if pending:
        raise ValueError("Unknown equipment preview")
    return result


def _joint(compiler, rig, row, nodes):
    """Locate a selected renderer inside its original avatar, including inactive siblings."""
    if row.get("meshNode") is not None:
        return row["meshNode"]
    model = rig.model
    key = row["transform"]
    name = nodes["node-" + key]["name"]
    parent = local(compiler.transforms[key].data.get("m_Father"))
    parent_name = nodes["node-" + parent]["name"]
    joint = _one((i for n in model["nodes"] if n["name"] == parent_name
                  for i in n.get("children", []) if model["nodes"][i]["name"] == name),
                 "equipment joint under " + parent_name)
    if joint not in rig.sources and "mesh" not in model["nodes"][joint]:
        item = read(compiler.output / row["mesh"])
        slots = mount_surface(model, joint, item, nodes[row["node"]]["materialSlots"])
        rig.patch["slots"].update(slots)
        rig.patch["hidden"].append(row["node"])
    return joint


class Assembly:
    def __init__(self, compiler, master, rows, levels, get_rig, config):
        self.lib = SurfaceLibrary(compiler)
        self.compiler, self.rows, self.levels = compiler, rows, levels
        self.rigs, self.get_rig = {}, get_rig
        self.visibility_sets = config.get("visibilitySets", False)
        if type(self.visibility_sets) is not bool:
            raise ValueError("Expected boolean visibilitySets")
        self.groups = _groups(master, config.get("preview", []))
        self.nodes = [{n["id"]: n for n in level["nodes"]} for level in levels]
        self.resources = [{n["id"]: n for n in level["resources"]} for level in levels]
        self.jobs = collect(compiler, master, rows)
        self.skipped = []
        self.controlled = {p["transform"] for job in self.jobs if job["kind"] != "active"
                           for items in job["parts"].values() for p in items}
        self.used, self.targets, self.bound = set(), {}, set()
        self.skins = {s["id"]: s for s in master["skins"]}
        for level in levels:
            level["unityEquipment"] = {"visibility": {}, "resources": []}

    def rig(self, anchor):
        host = anchor["node"]
        if host not in self.rigs:
            self.rigs[host] = EquipmentRig(self.get_rig(anchor), self.lib)
        return self.rigs[host]

    def remember(self, key, visible):
        for level, nodes in zip(self.levels, self.nodes):
            data = _data(nodes[key])
            level["unityEquipment"]["visibility"].setdefault(key, data.get("visible", True))
            data["visible"] = visible

    def visible(self, row):
        source = self.nodes[0][row["node"]]
        return self.levels[0]["unityEquipment"]["visibility"].get(
            row["node"], _data(source).get("visible", True))

    def static(self, row, group, position, part):
        node = row["node"]
        key = node
        if part.get("mesh"):
            if node not in self.targets:
                self.targets[node] = {}
                self.remember(node, False)
            source = self.nodes[0][node]
            material = self.material(part)
            ref = part["mesh"]
            token = ref["guid"], local(ref), material
            if token not in self.targets[node]:
                key = node + "-option-" + str(len(self.targets[node]) + 1)
                self.targets[node][token] = key
                original = source["resourceId"]
                same = (self.compiler.project.relative(self.compiler.project.resolve(ref)) == row["source"]
                        and local(ref) == str(row["fileID"]) and "staticBatch" not in row
                        and len({r[original]["asset"] for r in self.resources}) == 1)
                resource = None if same else self.lib.publish_static(ref, row["mesh"])
                for level, nodes, resources in zip(self.levels, self.nodes, self.resources):
                    if key in nodes or set(nodes[node]["materialSlots"]) != {"unity-slot-0"}:
                        raise ValueError("Invalid equipment renderer " + key)
                    item = deepcopy(nodes[node])
                    item.update(id=key, unityEquipmentSource=node, materialSlots={"unity-slot-0": material})
                    if resource:
                        rid = item["resourceId"] = resource["id"]
                        if rid not in resources:
                            level["resources"].append(resource)
                            level["unityEquipment"]["resources"].append(rid)
                            resources[rid] = resource
                        elif resources[rid] != resource:
                            raise ValueError("Equipment geometry collision")
                    nodes[key] = item
                    level["nodes"].append(item)
            key = self.targets[node][token]
        if part.get("mesh"):
            group.setdefault("portable", {})[key] = True
        if key not in group["static"]:
            if key in self.used:
                raise ValueError("Overlapping equipment renderer " + key)
            self.used.add(key)
            group["static"].append(key)
        if key not in group["nodes"][position-1]:
            group["nodes"][position-1].append(key)

    def material(self, part):
        if not part["material"]:
            return None
        tracks = getattr(self.compiler, "emission_tracks", {})
        return self.lib.material(part["material"], tracks.get(part["transform"]))

    def place(self, job, anchor, group, key, position, part):
        row = self.rows[part["transform"]]
        node = self.nodes[0][row["node"]]
        embedded = row.get("meshNode") is not None
        animated = "azure.animator" in node["components"]
        if job["kind"] == "active" and part["transform"] in self.controlled:
            return
        if job["kind"] == "common" and not embedded:
            if not self.visible(row) or (row["node"] in self.skipped):
                return
            if row["node"] not in self.targets and not animated:
                model = read(self.compiler.output / row["mesh"])
                if model["nodes"][0].get("extensions", {}).get("AZURE_node_opacity", {}).get("opacity") == 0:
                    self.skipped.append(row["node"])
                    return
        self.bound.add(key)
        if not anchor and not embedded and (not animated or job["kind"] == "active"):
            self.static(row, group, position, part)
            return
        rig = self.rig(anchor or row)
        if anchor or embedded:
            joint = _joint(self.compiler, rig, row, self.nodes[0])
        else:
            joint = _one((i for i, n in enumerate(rig.model["nodes"]) if "mesh" in n
                          and not n["name"].startswith("ChoiceClock_") and i not in rig.placements.values()),
                         "animated equipment renderer") if not rig.sources else _one(rig.sources, "source joint")
        carry = False
        if "material" in part:
            if job["kind"] == "common" and embedded:
                carry = True
            material = self.material(part)
            joint = rig.place(joint, part.get("mesh"), material)
        rig.add(group, position, joint, carry)

    def build(self):
        for job in self.jobs:
            group = self.groups[job["slot"]]
            anchor = None
            if job["kind"] == "model":
                bound = [self.rows[p["transform"]] for parts in job["parts"].values() for p in parts]
                anchor = next((row for row in bound if row.get("meshNode") is not None), None)
                if anchor is None:
                    raise ValueError("Missing animated model anchor")
                group["optional"] = True
            for key, parts in job["parts"].items():
                position = group["keys"].index(self.skins[key]["key"]) + 1
                if job["kind"] == "frame" and not parts:
                    self.bound.add(key)
                for part in parts:
                    self.place(job, anchor, group, key, position, part)
        if self.bound != set(self.skins):
            raise ValueError("No active visual for equipment " + str(sorted(set(self.skins) - self.bound)))
        for group in self.groups.values():
            selected = group["nodes"][group["initial"] - 1] if group["initial"] else []
            for key in group["static"]:
                if "unityEquipmentSource" not in self.nodes[0][key]:
                    self.remember(key, key in selected)
                else:
                    for nodes in self.nodes:
                        _data(nodes[key])["visible"] = key in selected
        layers = [layer for host, rig in self.rigs.items()
                  for layer in rig.commit(host, visibility_sets=self.visibility_sets)]
        return {"groups": list(self.groups.values()), "layers": layers, "changers": len(self.jobs),
                "bound": len(self.bound), "materials": len(self.lib.materials), "meshes": len(self.lib.geometry)}
