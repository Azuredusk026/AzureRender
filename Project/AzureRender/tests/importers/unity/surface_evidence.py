"""Observe event choices on the native Animator and verify the affected exported glTF surfaces."""
from catalog_evidence import HERE, literal
from speech_evidence import native_replay


def cases(actor, equipment, graph, model):
    sets = {v["parameter"]: v["choices"] for layer in graph["graphLayers"] for v in layer.get("visibilitySets", [])}
    clips = {q["name"]: q["clip"] for q in graph["states"] if "clip" in q}
    rows = {q["clip"]: q["events"] for q in graph["eventTracks"]}
    poses = actor["objectPoses"]
    mappings, members = {}, set()
    for role in sorted({row["role"] for row in poses.values()}):
        spec = equipment["props"][role]
        target, = [q for q in equipment["layers"] if spec["slot"] in q["axes"]]
        key = target["parameter"]
        cells = sets[key]
        if (target["node"] != actor["node"] or target["sizes"] != [spec["count"]]
                or len(cells) != spec["count"] or cells[0] or spec["initial"]):
            raise ValueError("Invalid prop visibility axis " + role)
        variants = spec.get("variants", {})
        offsets = {}
        for i, style in enumerate(variants.get("styles", []), 1):
            offsets.setdefault(style["offset"], i)
        stride = variants.get("stride", len(cells)-1)
        if (offsets and sorted(offsets) != list(range(0, len(cells)-1, stride))
                or len(offsets)*stride not in (0, len(cells)-1)):
            raise ValueError("Invalid visual variants for " + role)
        mappings[role] = dict(parameter=key, choices=cells, stride=stride,
                              variants=[dict(offset=k, index=i) for k, i in sorted(offsets.items())])
        indices = set().union(*cells)
        if not indices or indices & members:
            raise ValueError("Conflicting object surfaces")
        for i in indices:
            node = model["nodes"][i]
            if ("mesh" not in node or not model["meshes"][node["mesh"]]["primitives"]
                    or node["extensions"]["AZURE_node_opacity"]["opacity"] != 0):
                raise ValueError("Incorrect default prop visibility")
        members.update(indices)
    tests = []
    for name, entry in sorted(poses.items()):
        events = []
        for evt in sorted(rows.get(clips[name], []), key=lambda e: (e["seconds"], e["ordinal"])):
            changes = actor["events"].get(evt["name"], {}).get("parts")
            if changes:
                events.append(dict(name=evt["name"], ordinal=evt["ordinal"], seconds=evt["seconds"], index=changes[name]))
        tests.append(dict(name=name, events=events, **entry))
    if sum(len(q["events"]) for q in tests) != sum(len(a.get("parts", {})) for a in actor["events"].values()):
        raise ValueError("Event markers differ from visibility commands")
    return mappings, tests, sorted(members)


def visual_styles(data, equipment, mappings, model, slots):
    """Verify the exported leaf geometry, slot, resolved material and shared animated parent per piece."""
    parents = {child: i for i, node in enumerate(model["nodes"]) for child in node.get("children", [])}
    pieces, assets, styles = set(), set(), 0
    for role, control in mappings.items():
        if len(control["variants"]) < 2:
            continue
        group = equipment["props"][role]["variants"]
        unique, baseline = set(), None
        for style in group["styles"]:
            start = style["offset"] + 1
            cells = control["choices"][start:start+group["stride"]]
            shape = [sorted(parents[i] for i in cell) for cell in cells]
            if baseline is None:
                baseline = shape
            if shape != baseline:
                raise ValueError("Variant moved an animated prop to another parent")
            signatures = []
            for i in sorted(set().union(*cells)):
                mesh = model["meshes"][model["nodes"][i]["mesh"]]
                primitive, = mesh["primitives"]
                if "mesh" in model["nodes"][parents[i]] or "TEXCOORD_0" not in primitive["attributes"]:
                    raise ValueError("Overlapping or untextured prop replacement")
                material = model["materials"][primitive["material"]]
                key = slots[material["extras"]["azureSlotId"]]
                path = "assets:/material-" + key + ".azurematerial"
                if key not in assets:
                    doc = data.load(path)
                    if not doc["surface"]["materials"] or not doc["textures"]:
                        raise ValueError("Missing prop material " + key)
                    assets.add(key)
                signatures.append((parents[i], mesh["name"], key))
                pieces.add(i)
            unique.add(tuple(sorted(signatures)))
            styles += 1
        if len(unique) != len(group["styles"]):
            raise ValueError("Distinct source variants collapsed in the exported rig")
    return dict(replacements=len(pieces), materials=len(assets), styles=styles)


def verify(data, level, tables, library, setup, executable):
    canvas = tables["canvas"]
    actor = canvas["actor"]
    node, = [n for n in level["nodes"] if n["id"] == actor["node"]]
    resource, = [q for q in level["resources"] if q["id"] == node["resourceId"]]
    model = data.load(resource["asset"])
    graph = data.load(node["components"]["azure.animator"]["data"]["asset"])
    mappings, tests, members = cases(actor, canvas["equipment"], graph, model)
    script = "local controls="+literal(mappings)+"\nlocal cases="+literal(tests)+"\n"
    result = native_replay(executable, library, graph, setup+script+(HERE/"replay_event_surfaces.lua").read_text("utf8"))
    cells = sum(q["stride"]*len(q["variants"]) for q in mappings.values())
    if (result["cells"] != cells or not tests or result["poses"] != len(tests) or result["exits"] != len(tests)
            or result["events"] != sum(len(t["events"]) for t in tests)):
        raise ValueError("Incomplete object event replay")
    styles = visual_styles(data, canvas["equipment"], mappings, model, node["materialSlots"])
    return dict(members=members, selectors=len(mappings), **styles, **result)
