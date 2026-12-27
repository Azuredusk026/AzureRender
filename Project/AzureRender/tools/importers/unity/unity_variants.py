"""Discover and lower authored Unity exclusive variant groups.

The importer keeps the Unity hierarchy as the source of truth.  A variant set
is inferred only when a parent has several semantic environment children and
exactly one child is active in the authored scene.  The result is data driven
and can be selected by lighting-scenario name without project-specific glue.
"""

from unity_source import local


_TIME_NAMES = {"day", "sunset", "night", "cloudy", "rain"}
_DECORATION_FAMILIES = (
    ("headwear", ("hat", "beret")),
    ("headphone", ("headphone",)),
    ("eyewear", ("glasses", "sunglasses")),
    ("cup", ("cup", "mug")),
)


def _descendants(children, root):
    result = []
    pending = list(children.get(root, ()))
    while pending:
        key = pending.pop()
        result.append(key)
        pending.extend(children.get(key, ()))
    return result


def discover(docs, transforms, objects, children, active):
    """Return deterministic authored variant sets.

    Each entry has ``variants`` keyed by normalized child name and a
    ``default`` selected from the serialized active state.  The descendant
    transform IDs are retained so level writers can toggle only renderable
    descendants.  Non-environment hierarchies never match this contract.
    """
    names = {}
    for key, transform in transforms.items():
        owner = local(transform.data.get("m_GameObject"))
        game_object = objects.get(owner)
        if game_object is not None:
            names[key] = str(game_object.data.get("m_Name", "")).strip()
    result = []
    for parent, direct in children.items():
        candidates = []
        for child in direct:
            name = names.get(child, "")
            normalized = name.casefold()
            if normalized not in _TIME_NAMES:
                continue
            descendants = _descendants(children, child)
            # A time variant must carry renderable environment geometry.  The
            # mesh test is deliberately structural and works with prefabs.
            has_environment_mesh = False
            for node in [child, *descendants]:
                owner = local(transforms[node].data.get("m_GameObject"))
                if any(obj.kind in ("MeshRenderer", "SkinnedMeshRenderer")
                       and obj.data.get("m_Enabled", "1") != "0"
                       for obj in docs.values()
                       if local(obj.data.get("m_GameObject")) == owner):
                    has_environment_mesh = True
                    break
            if has_environment_mesh:
                candidates.append((normalized, child, descendants))
        if len(candidates) < 3:
            continue
        defaults = [row for row in candidates if active.get(row[1], False)]
        if len(defaults) != 1:
            continue
        fallbacks = []
        for key, name in names.items():
            if "base" not in name.casefold():
                continue
            descendants = _descendants(children, key)
            relevant = [key, *descendants]
            if not any(any(token in names.get(node, "").casefold()
                           for token in ("sky", "cloud", "fog"))
                       for node in relevant):
                continue
            if any(any(obj.kind in ("MeshRenderer", "SkinnedMeshRenderer")
                       and obj.data.get("m_Enabled", "1") != "0"
                       for obj in docs.values()
                       if local(obj.data.get("m_GameObject")) ==
                       local(transforms[node].data.get("m_GameObject")))
                   for node in relevant):
                fallbacks.append({"root": key, "descendants": descendants})
        result.append({
            "parent": parent,
            "default": defaults[0][0],
            "variants": {name: {"root": root, "descendants": descendants}
                         for name, root, descendants in sorted(candidates)},
            "fallbacks": fallbacks,
        })
    result.sort(key=lambda row: (row["parent"], tuple(row["variants"])))
    return result


def apply(level, variant_sets, selected=None):
    """Toggle renderable descendants in a level document.

    A missing selection keeps the authored default.  Unknown names are
    ignored so older scenario assets remain loadable.
    """
    if not variant_sets:
        return
    nodes = {node.get("id"): node for node in level.get("nodes", [])}
    for variant_set in variant_sets:
        name = str(selected or variant_set["default"]).casefold()
        choice = variant_set["variants"].get(name)
        if choice is None:
            continue
        chosen = set(choice["descendants"]) | {choice["root"]}
        for fallback in variant_set.get("fallbacks", ()):
            for transform in [fallback["root"], *fallback["descendants"]]:
                mesh = nodes.get("mesh-" + transform)
                if mesh is None:
                    continue
                renderable = mesh.get("components", {}).get("azure.renderable")
                if renderable is not None:
                    renderable.setdefault("data", {})["visible"] = False
        for variant in variant_set["variants"].values():
            for transform in [variant["root"], *variant["descendants"]]:
                mesh = nodes.get("mesh-" + transform)
                if mesh is None:
                    continue
                renderable = mesh.get("components", {}).get("azure.renderable")
                if renderable is None:
                    continue
                renderable.setdefault("data", {})["visible"] = transform in chosen
                # Unity's custom sky shell is rendered by a shader contract
                # outside the generic importer.  Textured sky layers remain
                # available while the unsupported shell is kept as a slot.
                if str(mesh.get("name", "")).casefold() == "skydome":
                    renderable["data"]["visible"] = False


def manifest(variant_sets):
    """Produce a compact public slot manifest for runtime selection."""
    return [{"default": row["default"],
             "fallbackCount": len(row.get("fallbacks", ())),
             "variants": {name: {"root": value["root"],
                                   "descendantCount": len(value["descendants"])}
                          for name, value in row["variants"].items()}}
            for row in variant_sets]


def discover_decoration_slots(docs, transforms, objects, children, active):
    """Expose authored sibling decoration choices as runtime data slots."""
    names = {}
    owners = {}
    for key, transform in transforms.items():
        owner = local(transform.data.get("m_GameObject"))
        owners[key] = owner
        game_object = objects.get(owner)
        if game_object is not None:
            names[key] = str(game_object.data.get("m_Name", "")).strip()

    def has_renderer(root):
        pending = [root]
        while pending:
            key = pending.pop()
            owner = owners.get(key)
            if any(obj.kind in ("MeshRenderer", "SkinnedMeshRenderer")
                   and obj.data.get("m_Enabled", "1") != "0"
                   and local(obj.data.get("m_GameObject")) == owner
                   for obj in docs.values()):
                return True
            pending.extend(children.get(key, ()))
        return False

    slots = []
    for parent, direct in children.items():
        for family, tokens in _DECORATION_FAMILIES:
            candidates = []
            for child in direct:
                name = names.get(child, "")
                if not any(token in name.casefold() for token in tokens) or not has_renderer(child):
                    continue
                candidates.append({"root": child, "name": name,
                                   "active": bool(active.get(child, False)),
                                   "descendants": _descendants(children, child)})
            if len(candidates) < 2 or sum(item["active"] for item in candidates) != 1:
                continue
            selected = next(item for item in candidates if item["active"])
            slots.append({"slot": family, "parent": parent,
                          "default": selected["root"],
                          "variants": sorted(candidates, key=lambda item: item["root"])})
    slots.sort(key=lambda row: (row["parent"], row["slot"]))
    return slots


def decoration_manifest(slots):
    """Return a compact, stable decoration-choice table for runtime hosts."""
    return [{"slot": row["slot"], "parent": row["parent"], "default": row["default"],
             "variants": [{"root": item["root"], "name": item["name"],
                           "active": item["active"],
                           "descendantCount": len(item["descendants"])}
                          for item in row["variants"]]}
            for row in slots]
