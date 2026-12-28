"""Discover and lower authored Unity exclusive variant groups.

The importer keeps the Unity hierarchy as the source of truth.  A variant set
is inferred only when a parent has several semantic environment children and
exactly one child is active in the authored scene.  The result is data driven
and can be selected by lighting-scenario name without project-specific glue.
"""

import json
from pathlib import Path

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


def apply_decoration_defaults(slots, config):
    """Apply declarative initial selections without changing the hierarchy.

    ``config`` is optional project data. Each rule names a slot and either a
    concrete variant name or a list of name fragments. ``selection: null``
    represents an intentionally empty slot. Unknown rules are ignored so the
    same runtime contract remains portable across scenes.
    """
    if not isinstance(config, dict):
        return slots
    rules = config.get("decorationDefaults", [])
    if not isinstance(rules, list):
        raise ValueError("runtime decorationDefaults requires an array")
    by_slot = {str(row.get("slot")): row for row in slots}
    for rule in rules:
        if not isinstance(rule, dict) or "slot" not in rule:
            raise ValueError("runtime decoration rule requires slot")
        row = by_slot.get(str(rule["slot"]))
        if row is None:
            continue
        if "selection" in rule:
            selected = rule["selection"]
            if selected is not None and not isinstance(selected, str):
                raise ValueError("runtime decoration selection requires a string or null")
            if selected is None:
                row["default"] = None
            else:
                matches = [item for item in row["variants"]
                           if str(item["root"]) == selected or str(item["name"]).casefold() == selected.casefold()]
                if len(matches) != 1:
                    raise ValueError(f"Unknown decoration selection {selected} for {row['slot']}")
                row["default"] = matches[0]["root"]
            if "hideAncestorNameContains" in rule:
                row["hideAncestorNameContains"] = _ancestor_name_tokens(rule)
            continue
        fragments = rule.get("nameContains", [])
        excludes = rule.get("nameExcludes", [])
        if isinstance(fragments, str):
            fragments = [fragments]
        if isinstance(excludes, str):
            excludes = [excludes]
        if not isinstance(fragments, list) or not isinstance(excludes, list):
            raise ValueError("runtime decoration name filters require arrays")
        fragments = [str(value).casefold() for value in fragments]
        excludes = [str(value).casefold() for value in excludes]
        matches = [item for item in row["variants"]
                   if (not fragments or all(token in str(item["name"]).casefold() for token in fragments))
                   and not any(token in str(item["name"]).casefold() for token in excludes)]
        if len(matches) != 1:
            raise ValueError(f"Decoration name filter is not unique for {row['slot']}")
        row["default"] = matches[0]["root"]
        if "hideAncestorNameContains" in rule:
            row["hideAncestorNameContains"] = _ancestor_name_tokens(rule)
    return slots


def _ancestor_name_tokens(rule):
    """Validate and normalize the optional hierarchy filter for instances."""
    values = rule.get("hideAncestorNameContains", ())
    if isinstance(values, str):
        values = [values]
    if not isinstance(values, list):
        raise ValueError("runtime decoration hideAncestorNameContains requires an array")
    return [str(value).casefold() for value in values if str(value).strip()]


def apply_decoration_state(nodes, slots, bindings=()):
    """Set initial render visibility while retaining every variant for swaps."""
    if isinstance(nodes, dict):
        nodes = nodes.get("nodes", [])
    by_id = {node.get("id"): node for node in nodes}
    binding_by_transform = {}
    shared_resources = set()
    for binding in bindings or ():
        transform = binding.get("transform") if isinstance(binding, dict) else None
        node_id = binding.get("node") if isinstance(binding, dict) else None
        # A meshNode binding addresses a submesh inside a shared glTF.  Its
        # visibility is persisted on the glTF node, so toggling the shared
        # level resource would hide the entire character.
        if transform is not None and node_id and binding.get("meshNode") is None:
            binding_by_transform.setdefault(str(transform), set()).add(str(node_id))
        elif node_id and binding.get("meshNode") is not None:
            shared_resources.add(str(node_id))
    for node_id in shared_resources:
        node = by_id.get(node_id)
        renderable = node.get("components", {}).get("azure.renderable") if node else None
        if renderable is not None:
            renderable.setdefault("data", {})["visible"] = True
    for row in slots:
        selected = str(row.get("default")) if row.get("default") is not None else None
        for item in row.get("variants", ()):
            visible = selected is not None and str(item["root"]) == selected
            for transform in [item["root"], *item.get("descendants", ())]:
                node = by_id.get("mesh-" + str(transform))
                targets = [node] if node else []
                targets.extend(by_id.get(node_id) for node_id in binding_by_transform.get(str(transform), ())
                               if by_id.get(node_id) is not None)
                for target in targets:
                    renderable = target.get("components", {}).get("azure.renderable")
                    if renderable is not None:
                        renderable.setdefault("data", {})["visible"] = visible


def apply_decoration_gltf_visibility(assets, slots, bindings=(), level_nodes=(), *, generated=()):
    """Enforce opacity and count affected sources, including ones already up to date."""
    hidden_names = set()
    for row in slots:
        selected = str(row.get("default")) if row.get("default") is not None else None
        for item in row.get("variants", ()):
            if selected is not None and str(item.get("root")) == selected:
                continue
            name = str(item.get("name", "")).strip().casefold()
            if name:
                hidden_names.add(name)
    parent_by_id = {}
    node_by_id = {}
    for node in level_nodes or ():
        if not isinstance(node, dict) or not node.get("id"):
            continue
        node_by_id[str(node["id"])] = node
        if node.get("parentId"):
            parent_by_id[str(node["id"])] = str(node["parentId"])
    ancestor_hides = []
    for row in slots:
        tokens = row.get("hideAncestorNameContains", ())
        if not tokens:
            continue
        selected = str(row.get("default")) if row.get("default") is not None else None
        selected_item = next((item for item in row.get("variants", ())
                              if str(item.get("root")) == selected), None)
        if selected_item is not None:
            source_name = str(selected_item.get("name", "")).casefold()
            ancestor_hides.append((source_name, tuple(str(token).casefold() for token in tokens)))
    if not hidden_names and not ancestor_hides:
        return 0
    by_mesh = {}
    for row in bindings or ():
        by_mesh.setdefault(Path(str(row.get("mesh", ""))).name, []).append(row)
    affected = 0
    for path in sorted(Path(assets).glob("*.gltf")):
        if path.name in generated and path.name not in by_mesh:
            continue
        try:
            document = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        nodes = document.get("nodes", [])
        if not isinstance(nodes, list):
            continue
        matches = [index for index, node in enumerate(nodes)
                   if isinstance(node, dict) and
                   str(node.get("name", "")).strip().casefold() in hidden_names]
        if not matches and (not ancestor_hides or path.name not in by_mesh):
            continue
        hide = set(matches)
        pending = list(matches)
        while pending:
            index = pending.pop()
            for child in nodes[index].get("children", ()):
                if type(child) is not int or not 0 <= child < len(nodes):
                    raise ValueError("Invalid glTF child binding")
                if child not in hide:
                    hide.add(child)
                    pending.append(child)
        for binding in by_mesh.get(path.name, ()) if ancestor_hides else ():
            source_name = Path(str(binding.get("source", ""))).stem.casefold()
            transform = binding.get("transform")
            if transform is None:
                continue
            level_id = "node-" + str(transform)
            ancestors = []
            current = level_id
            visited = set()
            while current in node_by_id:
                if current in visited:
                    raise ValueError("Cyclic decoration ancestor")
                visited.add(current)
                node = node_by_id[current]
                ancestors.append(str(node.get("name", "")).casefold())
                current = parent_by_id.get(current, "")
            for selected_name, tokens in ancestor_hides:
                normalized_selected = "".join(ch for ch in selected_name if ch.isalnum())
                level_name = str(node_by_id.get(level_id, {}).get("name", "")).casefold()
                normalized_source = "".join(ch for ch in (source_name + level_name) if ch.isalnum())
                if (normalized_selected and normalized_selected not in normalized_source):
                    continue
                if any(any(token in ancestor for ancestor in ancestors) for token in tokens):
                    if binding.get("meshNode") is None:
                        index = 0
                    else:
                        try:
                            index = int(binding["meshNode"])
                        except (TypeError, ValueError):
                            continue
                    if 0 <= index < len(nodes):
                        hide.add(index)
                    break
        if hide:
            affected += 1
            name = "AZURE_node_opacity"
            used = document.setdefault("extensionsUsed", [])
            value = {"schemaVersion": 1, "opacity": 0}
            if name in used and all(nodes[i].get("extensions", {}).get(name) == value for i in hide):
                continue
            for i in sorted(hide):
                nodes[i].setdefault("extensions", {})[name] = value
            if name not in used:
                used.append(name)
            path.write_text(json.dumps(document, ensure_ascii=False, indent=2) + "\n",
                            encoding="utf-8")
    return affected


def decoration_manifest(slots):
    """Return a compact, stable decoration-choice table for runtime hosts."""
    return [{"slot": row["slot"], "parent": row["parent"], "default": row["default"],
             **({"hideAncestorNameContains": row["hideAncestorNameContains"]}
                if row.get("hideAncestorNameContains") else {}),
             "variants": [{"root": item["root"], "name": item["name"],
                           "active": item["active"],
                           "initial": row.get("default") == item["root"],
                           "descendantCount": len(item["descendants"])}
                          for item in row["variants"]]}
            for row in slots]
