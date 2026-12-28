"""Join serialized Unity model changers to their Master rows and renderer bindings."""
from __future__ import annotations

from collections import defaultdict

from unity_source import local


def records(source, name):
    rows = {}
    for row in source.get(name, {}).get("m_list", []):
        key = int(row["Key"])
        if key in rows:
            raise ValueError("Duplicate equipment key in " + name)
        rows[key] = row["Value"]
    return rows


class _Scene:
    def __init__(self, compiler, rows):
        self.compiler, self.rows = compiler, rows

    def component(self, ref):
        data = self.compiler.docs[local(ref)].data
        key = self.compiler.owners[local(data["m_GameObject"])]
        if key not in self.rows:
            raise ValueError("Unbound equipment renderer " + key)
        return key

    def pair(self, mesh, renderer):
        key = self.component(mesh)
        if self.component(renderer) != key:
            raise ValueError("Equipment renderer and filter refer to different objects")
        return key

    def descendants(self, game_object):
        keys = [self.compiler.owners[local(game_object)]]
        found, seen = [], set()
        while keys:
            key = keys.pop()
            if key in seen:
                raise ValueError("Cycle in equipment root")
            seen.add(key)
            if key in self.rows:
                found.append({"transform": key})
            keys.extend(self.compiler.children.get(key, []))
        if not found:
            raise ValueError("No bound surfaces under equipment root " + local(game_object))
        return found

    def accessory(self, ref):
        data = self.compiler.docs[local(ref)].data
        seen = set()
        while "_sunglasses" in data:
            ident = local(data["_sunglasses"])
            if ident in seen:
                raise ValueError("Cycle in equipment selector")
            seen.add(ident)
            data = self.compiler.docs[ident].data
        return self.descendants(data["_object"])


def _part(transform, source):
    return {"transform": transform, "mesh": source.get("Mesh"), "material": source}


def _frames(scene, data, skins, models, values):
    frame = scene.pair(data["_frameMeshFilter"], data["_frameMeshRenderer"])
    lens = scene.component(data["_lensMeshFilter"])
    result = {}
    extra = set()
    for skin in skins:
        key = skin["id"]
        if key in values:
            value = values[key]
            result[key] = [_part(frame, value), {"transform": lens, "mesh": value["LensMesh"], "material": None}]
        elif models[skin["model"]]["key"].casefold().endswith("_none"):
            result[key] = []
        else:
            extra.add(skin["model"])
            if len(extra) > 1 or local(data.get("_sunglasses")) == "0":
                raise ValueError("Unresolved secondary equipment model")
            result[key] = scene.accessory(data["_sunglasses"])
    return result


def _parts(scene, data, kind, skins, models, values):
    if kind == "active":
        by_model, by_skin = records(data, "_modelObjs"), records(data, "_skinObjs")
        if set(by_model) - {x["model"] for x in skins} or set(by_skin) - {x["id"] for x in skins}:
            raise ValueError("Unknown equipment model or skin")
        result = {}
        for skin in skins:
            roots = by_model.get(skin["model"], []) + by_skin.get(skin["id"], [])
            result[skin["id"]] = [part for root in roots for part in scene.descendants(root)]
        return result
    if kind == "frame":
        return _frames(scene, data, skins, models, values)
    if set(values) != {skin["id"] for skin in skins}:
        raise ValueError("Incomplete equipment skin table")
    if kind == "texture":
        owner, = scene.descendants(data["m_GameObject"])
        return {k: [_part(owner["transform"], {"Material": data["_material"], "MainTex": texture})]
                for k, texture in values.items()}
    if kind == "model":
        model_rows = records(data, "_modelDatas")
        targets = {}
        for model, row in model_rows.items():
            target = scene.component(row["Renderer"])
            if {"transform": target} not in scene.descendants(row["ModelObj"]):
                raise ValueError("Renderer outside equipment model")
            targets[model] = target
        return {s["id"]: [_part(targets[s["model"]], values[s["id"]])] for s in skins}
    targets = [scene.pair(f, r) for f, r in zip(data["_meshFilters"], data["_meshRenderers"], strict=True)]
    if not targets:
        raise ValueError("Equipment changer has no renderers")
    return {k: [_part(target, value) for target in targets] for k, value in values.items()}


def collect(compiler, master, rows):
    """Match structures, never object names or scene-specific instance ids."""
    models = {row["id"]: row for row in master["models"]}
    owners, skins = {}, defaultdict(list)
    for row in master["skins"]:
        owners[row["id"]] = row["slot"]
        skins[row["slot"]].append(row)
    scene, jobs, covered = _Scene(compiler, rows), [], set()
    for ident, obj in compiler.docs.items():
        if obj.kind != "MonoBehaviour":
            continue
        data = obj.data
        if "_skinDatas" in data and "_frameMeshFilter" in data:
            kind = "frame"
        elif "_skinDatas" in data and "_modelDatas" in data:
            kind = "model"
        elif "_skinDatas" in data and "_meshFilters" in data:
            kind = "common"
        elif "_skinTextures" in data and "_material" in data:
            kind = "texture"
        elif "_modelObjs" in data and "_skinObjs" in data:
            kind = "active"
        else:
            continue
        values = records(data, "_skinTextures" if kind == "texture" else "_skinDatas")
        slots = {owners.get(key) for key in values}
        if "_categoryType" in data:
            slots.add(int(data["_categoryType"]))
        if len(slots) != 1 or not slots.issubset(skins):
            raise ValueError("Unknown or conflicting equipment slot at " + ident)
        slot, = slots
        parts = _parts(scene, data, kind, skins[slot], models, values)
        covered.update(k for k, group in parts.items() if group or kind == "frame")
        jobs.append({"slot": slot, "source": ident, "kind": kind, "parts": parts})
    if covered != set(owners):
        raise ValueError("Unbound equipment skins " + str(sorted(set(owners) - covered)))
    return jobs
