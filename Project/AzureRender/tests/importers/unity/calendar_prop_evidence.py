"""Trace calendar props from mounted selectors to glTF keys and live scene objects."""
import base64
import struct


def _single(items, label):
    rows = list(items)
    if len(rows) != 1:
        raise ValueError(f"Expected one {label}, found {len(rows)}")
    return rows[0]


def _scalars(model, key):
    acc = model["accessors"][key]
    span = model["bufferViews"][acc["bufferView"]]
    source = model["buffers"][span["buffer"]]
    prefix = "data:application/octet-stream;base64,"
    if (acc["type"] != "SCALAR" or acc["componentType"] != 5126 or span.get("byteStride", 4) != 4
            or not source["uri"].startswith(prefix)):
        raise ValueError("Expected contiguous embedded float samples")
    raw = base64.b64decode(source["uri"][len(prefix):], validate=True)
    start = span.get("byteOffset", 0) + acc.get("byteOffset", 0)
    if (len(raw) != source["byteLength"] or start < 0 or acc.get("byteOffset", 0) < 0
            or acc.get("byteOffset", 0) + 4 * acc["count"] > span["byteLength"]):
        raise ValueError("Invalid equipment sampler extent")
    return list(struct.unpack_from("<" + str(acc["count"]) + "f", raw, start))


def _keys(model, clip, channel):
    sampler = clip["samplers"][channel["sampler"]]
    if sampler["interpolation"] != "STEP" or _scalars(model, sampler["input"]) != [0., .5, 1.]:
        raise ValueError("Expected a binary equipment track")
    return _scalars(model, sampler["output"])


def _opacity(node):
    return node.get("extensions", {}).get("AZURE_node_opacity", {}).get("opacity", 1.)


def _ancestors(nodes, members):
    parents = {}
    for i, node in enumerate(nodes):
        for k in node.get("children", []):
            if k in parents:
                raise ValueError("Ambiguous parent in equipment rig")
            parents[k] = i
    for member in members:
        key, seen = member, set()
        while key in parents:
            key = parents[key]
            if key in seen or _opacity(nodes[key]) == 0:
                raise ValueError(f"Equipment joint {member} has cyclic or hidden ancestor {key}")
            seen.add(key)


def _morph(model, layer):
    mask = _single(layer["morphChannels"], "equipment mask")
    state = _single(layer["graph"]["states"], "equipment state")
    if (mask["clip"] != state["clip"] or layer["id"] != state["timeParameter"]
            or layer["blendMode"] != "override" or layer["weight"] != 1.):
        raise ValueError("Unbound equipment state")
    clip = model["animations"][mask["clip"]]
    target = _single(mask["targets"], "morph target")
    node = model["nodes"][mask["node"]]
    names = model["meshes"][node["mesh"]]["extras"]["targetNames"]
    channel = _single((c for c in clip["channels"] if c["target"]["path"] == "weights"), "weight channel")
    values = _keys(model, clip, channel)
    samples = values[target::len(names)]
    if (channel["target"]["node"] != mask["node"] or len(values) != len(names)*3
            or samples[0] != node["weights"][target] or samples[0] == samples[1] or samples[1] != samples[2]):
        raise ValueError("Unbound equipment morph")
    joints = []
    for item in clip["extensions"]["AZURE_node_opacity"]["channels"]:
        key = item["node"]
        if _keys(model, clip, item) != [0., 1., 1.] or _opacity(model["nodes"][key]) != 0 or key in joints:
            raise ValueError("Missing prop visibility keys")
        joints.append(key)
    if not joints:
        raise ValueError("Empty prop set")
    return dict(node=mask["node"], target=target, name=names[target], values=samples, joints=joints)


def rig_report(controls, graph, model):
    members, targets, masks = set(), set(), {}
    native = {item["parameter"]: item for layer in graph["graphLayers"] for item in layer.get("visibilitySets", [])}
    visited = set()
    for row in controls:
        name = row["parameter"]
        if name in visited or len(row["axes"]) != 1:
            raise ValueError("Expected independent selector for " + name)
        visited.add(name)
        if name in native:
            group = native[name]
            if group["encoding"] != "normalized" or row["sizes"] != [len(group["choices"])]:
                raise ValueError("Incompatible selector for " + name)
            joints = set().union(*group["choices"])
        else:
            layer = _single((v for v in graph["graphLayers"] if v["id"] == name), "equipment layer")
            shape = masks[name] = _morph(model, layer)
            if row["sizes"] != [2] or (shape["node"], shape["target"]) in targets:
                raise ValueError("Conflicting morph ownership")
            targets.add((shape["node"], shape["target"]))
            joints = set(shape["joints"])
        if members & joints:
            raise ValueError("Conflicting mesh ownership")
        members.update(joints)
    if not native.keys() <= visited or not masks:
        raise ValueError("Incomplete selector coverage")
    _ancestors(model["nodes"], members)
    return dict(masks=masks, selectors=len(native), joints=len(members))


def calendar_props(data, level, view, master):
    rows = {n["id"]: n for n in level["nodes"]}
    actor = rows[view["actor"]["node"]]
    mesh = _single((r for r in level["resources"] if r["id"] == actor["resourceId"]), "equipped mesh")
    graph = data.load(actor["components"]["azure.animator"]["data"]["asset"])
    spec = view["equipment"]
    controls = [r for r in spec["layers"] if r["node"] == actor["id"]]
    report = rig_report(controls, graph, data.load(mesh["asset"]))
    report["events"] = {}
    for prop in spec["props"].values():
        if "calendar" not in prop:
            continue
        key = prop["calendar"]["key"]
        event = _single((x for x in master["episodes"]["calendar"]["ordered"] if x["key"] == key), "event")
        choice = _single((r for r in controls if r["axes"] == [prop["slot"]]), "event selector")
        if (master["chapters"][event["index"]-1]["id"] != prop["calendar"]["chapter"]
                or any(rows[k]["components"]["azure.renderable"]["data"]["visible"] for k in prop["static"])
                or key in report["events"]):
            raise ValueError("Mismatched event decoration " + key)
        report["events"][key] = dict(static=prop["static"], selector=choice["parameter"])
    if not report["events"]:
        raise ValueError("No active calendar controls")
    return report
