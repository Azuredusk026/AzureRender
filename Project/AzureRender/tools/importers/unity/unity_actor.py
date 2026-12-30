"""Bind typed animation parameters, authored events and phase-specific input areas."""
from __future__ import annotations

import json
from math import isfinite

from unity_interaction import collider_rectangles
from unity_master import enum_members
from unity_source import local


def _one(rows, label):
    values = list(rows)
    if len(values) != 1:
        raise ValueError(f"Expected one {label}, got {len(values)}")
    return values[0]


def _enum(project, source, kind):
    path = (project.root / source).resolve(strict=True)
    if path.suffix != ".cs" or not path.is_relative_to(project.assets):
        raise ValueError("Expected a Unity script under Assets")
    return enum_members(project.read(path).decode("utf-8-sig"), kind)


class MotionTable:
    def __init__(self, model, graph, members):
        self.model = model
        self.graph = graph
        self.states = {s["name"]: s for s in graph["states"]}
        self.ids = {key: index for index, key in members.items()}
        self.parameters = {p["name"]: p["type"] for p in graph["parameters"]}

    def triggers(self):
        return {str(index): name for name, index in self.ids.items() if self.parameters.get(name) == "trigger"}

    def story_entries(self, named, parameter, books):
        """Complete stationary starts from authored, unambiguous integer destinations."""
        bindings = dict(named)
        cues = {"Text", "VoiceText", "PomodoroVoiceText", "ChangeMotion", "AddTextLoop"}
        required = {row["body"] for book in books for row in book["rows"]
                    if row["op"] in cues and row.get("body", -1) >= 0 and str(row["body"]) not in named}
        targets = {body: set() for body in sorted(required)}
        for edge in self.graph.get("transitions", ()):
            for cond in edge.get("conditions", ()):
                if (cond["parameter"] == parameter and cond["op"] == "==" and cond["value"] in targets):
                    targets[cond["value"]].add(edge["to"])
        for body, matches in targets.items():
            name = _one(matches, "story motion target " + str(body))
            if name.startswith("@") or self.states.get(name, {}).get("clip") is None:
                raise ValueError("Story entry has no clip: " + name)
            bindings[str(body)] = name
        return bindings

    def reference(self, key):
        if key not in self.ids:
            raise ValueError("Unknown motion " + key)
        item = {"value": self.ids[key]}
        if self.parameters.get(key) == "trigger":
            item["trigger"] = key
        return item

    def motion(self, key, target=None):
        entry = self.reference(key)
        name = target or key
        state = self.states.get(name) or _one((s for s in self.states.values()
                                               if s["name"].split("/")[-1] == name), "state " + name)
        clip = self.model["animations"][state["clip"]]
        duration = max(self.model["accessors"][s["input"]]["max"][0] for s in clip["samplers"])
        if not isfinite(duration) or not 0 < duration <= 600:
            raise ValueError("Invalid motion duration")
        return dict(entry, state=state["name"], duration=duration)

    def gesture(self, key, source, cooldown):
        entry = self.reference(key)
        if "trigger" not in entry:
            raise ValueError("Expected gesture trigger " + key)
        lo, hi = [float(source["BaseDelaySeconds" + k]) for k in ("Min", "Max")]
        limit = float(source[cooldown + "InvalidSeconds"])
        if not 0 <= lo <= hi <= 3600 or not 0 <= limit <= 86400:
            raise ValueError("Invalid gesture delay")
        return dict(entry, delay=(lo + hi) / 2, cooldown=limit)


def phases(table, config, ai, docs, project):
    result = {}
    for key, kind in (("input", "int"), ("face", "int"), ("talk", "bool"), ("look", "float")):
        name = config[key]
        if table.parameters.get(name) != kind:
            raise ValueError("Missing actor parameter " + name)
        result[key] = name
    result["triggers"] = table.triggers()
    if config.get("signalMethod"):
        from unity_event_animators import trigger_plan
        code = project.read(project.root / config["source"]).decode("utf-8-sig")
        result.update(trigger_plan(code, config["signalMethod"], config["enum"], config["input"], result["triggers"]))
    result["phases"], result["gestures"], result["moves"] = {}, {}, {}
    for name in ("rest", "work"):
        part = config[name]
        result["phases"][name] = table.motion(part["base"])
        result["moves"][name] = table.motion(part["move"])
        source = docs[local(ai[part["controller"]])].data
        if part.get("weighted"):
            from unity_motion_weights import motion_weights
            script = project.resolve(source["m_Script"])
            if script.suffix != ".cs" or "gestures" in part:
                raise ValueError("Expected a single weighted motion controller")
            code = project.read(script).decode("utf-8-sig")
            result.setdefault("weights", {})[name] = motion_weights(code, source, table, config["input"], part["base"])
        else:
            result["gestures"][name] = [table.gesture(k, source, v) for k, v in part["gestures"].items()]
    if "invitation" in config:
        from unity_action_pool import invitation
        base, pool = invitation(project, config["invitation"], ai, docs, table, config["input"])
        result["phases"]["invite"] = base
        result.setdefault("weights", {})["invite"] = pool
    result["click"] = table.motion(config["click"])
    result["farewell"] = table.motion(config["farewell"])
    start, wait, finish = config["greeting"]
    if "trigger" not in table.reference(finish):
        raise ValueError("Expected a greeting exit trigger")
    result["greeting"] = dict(table.motion(start, wait), finish=finish)
    return result


def event_actions(events, effects, aliases, groups):
    normalized = {k.replace("_", "").casefold(): k for k in effects}
    if len(normalized) != len(effects) or set(aliases.values()) - set(effects):
        raise ValueError("Unknown or ambiguous animation effect")
    result = {}
    for name in sorted(set(events)):
        target = normalized.get(name.replace("_", "").casefold())
        sound = aliases.get(name, target or normalized.get(name.removeprefix("Play").replace("_", "").casefold()))
        action = {}
        if sound:
            action["effect"] = sound
        for group, names, prefix, states in groups:
            matches = [(i, key) for i, key in names.items() if prefix + key == name]
            if matches:
                if "group" in action:
                    raise ValueError("Conflicting animation commands for event " + name)
                (value, key), = matches
                action["group"] = dict(group, value=value)
                if key in states:
                    action["group"]["state"] = key
        if action:
            result[name] = action
    return result


def action_styles(name, rectangles):
    def css(area):
        return "".join(f"{k}:{100*x:.6g}%;" for k, x in zip(("left", "top", "width", "height"), area))
    return (f"#{name}{{position:absolute;background-color:transparent;border-width:0;padding:0;"
            f"pointer-events:auto;{css(rectangles['rest'])}}}\n"
            + "".join(f"#{name}.{key}{{{css(rectangles[key])}}}\n" for key in ("work", "invite") if key in rectangles))


def _parts(assembly, ref):
    compiler = assembly.compiler
    key = local(ref)
    obj = compiler.docs[key]
    root = compiler.owners[key if obj.kind == "GameObject" else local(obj.data["m_GameObject"])]
    stack, seen = [root], set()
    while stack:
        key = stack.pop()
        if key in seen:
            raise ValueError("Cyclic actor equipment")
        seen.add(key)
        if key in assembly.rows:
            yield assembly.rows[key]
        stack.extend(compiler.children.get(key, ()))


def _group(assembly, props, source, rule):
    nodes, states = [], None
    param = rule["parameter"]
    for key in rule["controllers"]:
        for row in _parts(assembly, props[key]):
            node = assembly.nodes[0][row["node"]]
            if not node["components"]["azure.renderable"]["data"].get("visible", True):
                continue
            motion = node["components"].get("azure.animator")
            if not motion or row["node"] in nodes:
                continue
            path = motion["data"]["asset"].removeprefix("assets:/").removeprefix("choices-")
            folder = assembly.compiler.output
            if (folder / path).resolve().parent != folder.resolve() or not path.endswith(".json"):
                raise ValueError("Expected local actor graph")
            graph = json.loads((folder / path).read_bytes())
            if not any(p["name"] == param and p["type"] == "int" for p in graph.get("parameters", ())):
                continue
            available = {s["name"] for s in graph["states"]}
            states = available if states is None else states & available
            nodes.append(row["node"])
    if not nodes:
        raise ValueError("Missing animated prop " + rule["enum"])
    values = _enum(assembly.compiler.project, source, rule["enum"])
    return ({"nodes": sorted(nodes), "parameter": param}, values, rule.get("prefix", ""),
            states if rule.get("play") else set())


def _props(assembly, props, rig, config, actions, events):
    axes = {}
    for role, rule in config["joints"].items():
        row = _one(_parts(assembly, props[rule["source"]]), role + " renderer")
        joint = row.get("meshNode")
        if joint is None:
            joint = rig.patch["attachments"][row["transform"]]
        elif row["node"] != rig.patch["host"]:
            raise ValueError("Prop belongs to a different actor")
        if "mesh" not in rig.model["nodes"][joint]:
            raise ValueError("Missing rig prop mesh")
        key = max([*assembly.groups.keys(), *rig.axes.keys()]) + 1
        initial = int(rule["initial"])
        rig.axes[key] = {"slot": key, "choices": [[], [joint]], "initial": initial}
        axes[role] = {"slot": key, "initial": initial}
        room = list(_parts(assembly, props[rule["room"]])) if rule.get("room") else []
        for r in room:
            if r.get("meshNode") is not None:
                raise ValueError("Expected a separate scene prop")
            assembly.remember(r["node"], not initial)
        for name, visible in zip(rule["events"], (True, False), strict=True):
            if name not in events:
                raise ValueError("Missing prop event " + name)
            action = actions.setdefault(name, {})
            action["joint"] = {"role": role, "visible": visible}
            if room:
                action["hidden" if visible else "shown"] = [r["node"] for r in room]
    for name, visible in zip(config["carry"], (True, False), strict=True):
        if name not in events:
            raise ValueError("Missing carry event " + name)
        actions.setdefault(name, {})["carry"] = visible
    return axes


def mouth_control(graph, talk):
    layer = _one((layer for layer in graph["graphLayers"] if any(
        c["parameter"] == talk for edge in layer.get("graph", {}).get("transitions", ())
        for c in edge.get("conditions", ()))), "mouth layer")
    name = "MouthWeight"
    if "weightParameter" in layer or name in {p["name"] for p in graph["parameters"]}:
        raise ValueError("Ambiguous mouth control")
    layer["weightParameter"] = name
    graph["parameters"].append({"name": name, "type": "float", "default": 0.})
    return name


def compile_actor(assembly, activity, master, config, target, aspect):
    """Read AI timings and object references from the same serialized controller."""
    compiler = assembly.compiler
    anchor = assembly.rows[activity["anchor"]]
    host = anchor["node"]
    rig = assembly.rig(anchor)
    graph = rig.patch["graph"]
    table = MotionTable(rig.model, graph, _enum(compiler.project, config["source"], config["enum"]))
    required = [config["objects"], *(config[q]["controller"] for q in ("work", "rest"))]
    ai = _one((o.data for o in compiler.docs.values() if o.kind == "MonoBehaviour"
               and all(k in o.data for k in required)), "activity controller")
    spec = phases(table, config, ai, compiler.docs, compiler.project)
    if config.get("conversation"):
        from unity_conversation import bind_conversation
        spec["conversation"] = bind_conversation(compiler, config["conversation"], ai, master)
    if spec["phases"]["rest"]["state"] != graph["initial"]:
        raise ValueError("Rest phase must match the initial activity")
    props = compiler.docs[local(ai[config["objects"]])].data
    groups = [_group(assembly, props, config["objectSource"], rule) for rule in config["companions"]]
    events = {evt["name"] for item in graph.get("eventTracks", ()) for evt in item["events"]}
    effects = [e["key"] for e in master["interaction"]]
    actions = event_actions(events, effects, config.get("effects", {}), groups)
    for name in sorted(events.intersection(master.get("motionAudio", {}).get("events", {}))):
        action = actions.setdefault(name, {})
        action.pop("effect", None)
        action["interaction"] = name
    if config.get("motionVoices"):
        from unity_motion_speech import bind_motion_speech
        bind_motion_speech(compiler, config["motionVoices"], events, master, actions)
    if config.get("voiceTiming"):
        from unity_voice_timing import bind_timing
        spec["voiceTiming"] = bind_timing(compiler, ai, config["voiceTiming"], table, master, config["input"],
                                          config["source"])
    axes = _props(assembly, props, rig, config, actions, events)
    if config.get("carrySites"):
        from unity_carry_sites import bind_sites
        bind_sites(assembly, props, config, actions, events, _parts)
    if config.get("eventAnimators"):
        from unity_event_animators import bind_companions
        spec["hidden"] = bind_companions(assembly, props, config, events, actions, _parts, graph)
    for rule in config.get("costumes", []):
        from unity_costume import costume_axis
        if rule["command"] in axes:
            raise ValueError("Conflicting actor prop command")
        axes[rule["command"]] = costume_axis(assembly, rig, master, rule, _parts)
    root = assembly.nodes[0][host]["parentId"].removeprefix("node-")
    clips = {k: table.states[v["state"]]["clip"] for k, v in spec["phases"].items()}
    areas = collider_rectangles(compiler, rig.model, root, config["layer"], clips, aspect)
    if "stage" in config:
        from unity_stage_objects import bind_objects, cue_timing
        if config.get("tweenSettings"):
            spec.update(cue_timing(compiler.project, table, master["chapters"], config))
        for event in config.get("eventProps", []):
            from unity_story_props import event_axis
            axis = event_axis(assembly, rig, master, event, _parts, spec["defaultEase"])
            if axis["scenario"] in axes:
                raise ValueError("Duplicate event prop")
            axes[axis["scenario"]] = axis
        if master.get("episodes", {}).get("calendar") and config.get("eventProps"):
            from unity_calendar_props import room_props
            sources = {k: _one({o[k] for o in config["eventProps"]}, "shared event "+k) for k in ("wardrobe", "reader")}
            room_props(assembly, rig, master, sources, axes, _parts)
        objects = bind_objects(assembly, config, groups, table, actions, master)
        if objects:
            objects["entryStates"] = table.story_entries(objects["entryStates"], config["input"], master["chapters"])
            spec["objects"] = objects
        initial, signal = config["stage"]
        if table.parameters.get(signal) != "trigger":
            raise ValueError("Missing story entry trigger")
        spec.update(stage=dict(table.motion(initial), trigger=signal), mouth=mouth_control(graph, spec["talk"]),
                    clear=[rule["events"][1] for rule in config["joints"].values()] + [config["carry"][1]])
    if config.get("eventSurfaces"):
        from unity_event_surfaces import bind_surfaces
        spec["objectPoses"] = bind_surfaces(assembly, rig, props, config, events, actions, axes, _parts)
    if master.get("departures"):
        from unity_departure_motion import bind
        spec["departures"] = bind(compiler, ai, config, table, axes, master["departures"])
    if config.get("cycle"):
        from unity_activity_states import compile_cycle
        spec["cycle"] = compile_cycle(compiler, ai, config, table, spec, master["motionAudio"])
    selected = sum("initialPose" in rule for rule in config.get("eventAnimators", []))
    if selected:
        from unity_companion_pose import bind_poses
        pairs = spec.get("cycle", {}).get("alternating", [])
        if selected != sum("pose" in item for item in pairs):
            raise ValueError("Every requested entry pose must bind to an alternating activity")
        bind_poses(assembly, pairs, actions)
    spec.update(node=host, events=actions, trigger=target, areas=areas)
    return spec, axes


def prop_events(patch, rule, item, graph):
    names = {s["name"]: item["animations"][s["clip"]]["name"] for s in graph["states"] if "clip" in s}
    pending, result = set(rule), []
    for track in patch["graph"]["eventTracks"]:
        for event in track["events"]:
            key = event["name"]
            if key in rule:
                pending.discard(key)
                result.append((patch["model"]["animations"][track["clip"]], names[rule[key]], event["seconds"]))
    if pending:
        raise ValueError("Unknown prop animation events " + str(sorted(pending)))
    return result


def actor_initial(compiler, patch, config, activity):
    table = MotionTable(patch["model"], patch["graph"], _enum(compiler.project, config["source"], config["enum"]))
    rest = table.motion(config["rest"]["base"])
    return dict(activity, state=rest["state"], parameters={config["input"]: rest["value"]})
