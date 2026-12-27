"""Lower Unity nested state machines into Azurerender's v6 graph per layer.

IDs in the coverage sets are source document IDs, never expanded edge indices.
The caller owns the motion cache, the graph owns only clip indices and timing.
"""
from collections import defaultdict
import math

from unity_source import external, local


PARAMETERS = {"1": ("float", "m_DefaultFloat", float), "3": ("int", "m_DefaultInt", int),
              "4": ("bool", "m_DefaultBool", lambda v: bool(int(v))),
              "9": ("trigger", "m_DefaultBool", lambda v: False)}
OPERATORS = {"1": "==", "2": "==", "3": ">", "4": "<", "6": "==", "7": "!="}
KINDS = {"states": "AnimatorState", "stateTransitions": "AnimatorStateTransition",
         "machineTransitions": "AnimatorTransition"}


def parameters(obj):
    result = []
    names = set()
    for param in obj.data.get("m_AnimatorParameters", []):
        kind, field, convert = PARAMETERS[param["m_Type"]]
        name = param["m_Name"]
        if not name or name in names or len(name.encode()) > 64:
            raise ValueError("Invalid or duplicate controller parameter " + name)
        names.add(name)
        result.append({"name": name, "type": kind, "default": convert(param.get(field, 0))})
    return result


def conditions(tr, types):
    tests = []
    for cond in tr.data.get("m_Conditions", []):
        name, mode = cond["m_ConditionEvent"], cond["m_ConditionMode"]
        if name not in types or mode not in OPERATORS:
            raise ValueError(f"Invalid condition at {tr.source_id}: {name} mode {mode}")
        kind = types[name]
        threshold = float(cond.get("m_EventTreshold", cond.get("m_EventThreshold", 0)))
        if (kind == "trigger" and mode != "1" or
                (kind in ("bool", "trigger")) != (mode in ("1", "2")) or not math.isfinite(threshold)):
            raise ValueError(f"Condition incompatible with {kind} parameter {name}")
        value = mode == "1" if mode in ("1", "2") else int(threshold) if kind == "int" else threshold
        tests.append({"parameter": name, "op": OPERATORS[mode], "value": value})
    if len(tests) > 32:
        raise ValueError("Transition exceeds the 32 condition budget")
    return tests


def _active(docs, refs):
    choices = [docs[local(ref)] for ref in refs if docs[local(ref)].data.get("m_Mute") != "1"]
    solo = [tr for tr in choices if tr.data.get("m_Solo") == "1"]
    return solo or choices


class Layer:
    def __init__(self, project, docs, root, params, motion):
        self.project, self.docs, self.root = project, docs, root
        self.params, self.motion = params, motion
        self.types = {p["name"]: p["type"] for p in params}
        self.entries, self.parents, self.exits = {}, {}, {}
        self.source, self.names, self.routes = {}, {}, {}
        self.states, self.clips, self.restarts = {}, {}, {}
        self.edges, self.timed = [], {}
        self.compiled = defaultdict(set)
        self.declared = defaultdict(set)
        self.walk(root, "", None, [])

    def walk(self, mid, prefix, parent, inherited):
        if mid in self.parents:
            raise ValueError("Duplicate or cyclic nested state machine")
        self.parents[mid] = parent
        data = self.docs[mid].data
        any_refs = data.get("m_AnyStateTransitions", [])
        self.declared["stateTransitions"].update(map(local, any_refs))
        choices = inherited + _active(self.docs, any_refs)
        for ref in data.get("m_ChildStates", []):
            sid = local(ref["m_State"])
            state = self.docs[sid]
            name = prefix + state.data["m_Name"]
            if sid in self.source or name in self.states or not name:
                raise ValueError("Duplicate or empty state identity: " + name)
            self.declared["states"].add(sid)
            refs = state.data.get("m_Transitions", [])
            self.declared["stateTransitions"].update(map(local, refs))
            self.source[sid] = mid, choices + _active(self.docs, refs)
            self.names[sid] = name
            clip = self.motion(state)
            self.add_state(name, clip)
            if state.data.get("m_TimeParameterActive") == "1":
                parameter = state.data.get("m_TimeParameter", "")
                if self.types.get(parameter) != "float" or clip.loop or not .01 <= clip.duration <= 600:
                    self.project.warning(state, "m_TimeParameter", "invalid-time-parameter")
                else:
                    self.states[name].update(timeParameter=parameter, duration=clip.duration)
            self.compiled["states"].add(sid)
        for ref in data.get("m_ChildStateMachines", []):
            child = local(ref["m_StateMachine"])
            self.walk(child, prefix + self.docs[child].data["m_Name"] + "/", mid, choices)
        entry_refs = data.get("m_EntryTransitions", [])
        self.declared["machineTransitions"].update(map(local, entry_refs))
        self.entries[mid] = _active(self.docs, entry_refs)
        exits = data.get("m_StateMachineTransitions", [])
        pairs = exits.items() if isinstance(exits, dict) else ((local(p["first"]), p["second"]) for p in exits)
        for child, refs in pairs:
            self.declared["machineTransitions"].update(map(local, refs))
            self.exits[child] = _active(self.docs, refs)

    def add_state(self, name, clip):
        self.states[name] = {"name": name, "clip": clip.index, "loop": clip.loop}
        self.clips[name] = clip
        return name

    def unique(self, base):
        while base in self.states:
            base += "_"
        return base

    def default(self, mid):
        sid = local(self.docs[mid].data.get("m_DefaultState"))
        if sid not in self.names:
            raise ValueError(f"State machine {mid} has no resolvable default state")
        return self.names[sid]

    def destination(self, tr, mid):
        if tr.data.get("m_IsExit") == "1":
            return self.route(mid, True)
        sid = local(tr.data.get("m_DstState"))
        if sid != "0":
            if sid not in self.names:
                raise ValueError(f"Unresolved destination state {sid} at {tr.source_id}")
            return self.names[sid]
        target = local(tr.data.get("m_DstStateMachine"))
        if target not in self.entries:
            raise ValueError(f"Unresolved destination machine {target} at {tr.source_id}")
        return self.route(target, False)

    def fallback(self, source, target, **clock):
        # A native zero-time timeline could preempt a decision on re-entry.
        # An ordered tautology runs only after all authored predicates fail.
        param = next((p for p in self.params if p["type"] != "trigger"), None)
        if param is None:
            name = "__unity_entry"
            while name in self.types:
                name += "_"
            param = {"name": name, "type": "bool", "default": True}
            self.types[name] = "bool"
            self.params.append(param)
        self.edges.append({"from": source, "to": target, "match": "any", "blendSeconds": 0., **clock,
                           "conditions": [{"parameter": param["name"], "op": op, "value": param["default"]}
                                          for op in ("==", "!=")]})

    def route(self, mid, exiting):
        key = (mid, exiting)
        if key in self.routes:
            if not self.routes[key]:
                raise ValueError("Cyclic machine routing without a state")
            return self.routes[key]
        self.routes[key] = None
        choices = self.exits.get(mid, []) if exiting else self.entries[mid]
        parent = self.parents[mid]

        def otherwise():
            if not exiting:
                return self.default(mid)
            return self.route(parent, True) if parent else self.route(self.root, False)

        if not choices:
            target = otherwise()
        elif not choices[0].data.get("m_Conditions"):
            target = self.destination(choices[0], parent if exiting else mid)
            self.compiled["machineTransitions"].add(choices[0].source_id)
        else:
            # Share a decision node across all callers, avoiding the Cartesian
            # product of Any State, child exits and conditional machine entries.
            name = self.unique(("@exit/" if exiting else "@entry/") + mid)
            target = self.add_state(name, self.clips[self.default(mid)])
            for tr in choices:
                dst = self.destination(tr, parent if exiting else mid)
                tests = conditions(tr, self.types)
                self.compiled["machineTransitions"].add(tr.source_id)
                if not tests:
                    self.fallback(name, dst)
                    break
                self.edges.append({"from": name, "to": dst, "blendSeconds": 0., "conditions": tests})
            else:
                self.fallback(name, otherwise())
        self.routes[key] = target
        return target

    def edge(self, sid, mid, tr):
        name = self.names[sid]
        target = self.destination(tr, mid)
        data = tr.data
        if target == name:
            if data.get("m_CanTransitionToSelf", "0") != "1":
                return
            if name not in self.restarts:
                self.restarts[name] = self.add_state(self.unique("@restart/" + name), self.clips[name])
            target = self.restarts[name]
        source_clip = self.clips[name]
        seconds = float(data.get("m_TransitionDuration", 0))
        if data.get("m_HasFixedDuration") != "1":
            seconds *= source_clip.duration
        start = float(data.get("m_TransitionOffset", 0)) * self.clips[target].duration
        has_exit = data.get("m_HasExitTime") == "1"
        exit_time = float(data.get("m_ExitTime", 1))
        after = exit_time * source_clip.duration if has_exit else 0.
        if not 0 <= seconds <= 10 or not 0 <= start <= 600 or not 0 <= after <= 600:
            self.project.warning(tr, "m_TransitionDuration", "transition-outside-runtime-clock-range")
            return
        edge = {"from": name, "to": target, "blendSeconds": seconds}
        tests = conditions(tr, self.types)
        if has_exit:
            edge["afterSeconds"] = after
        if has_exit and not tests:
            edge["startSeconds"] = start
            self.timed.setdefault(name, []).append((edge, tr))
            return
        if not tests:
            self.project.warning(tr, "m_Conditions", "unconditional-edge-without-exit-time")
            return
        if has_exit and source_clip.loop and exit_time < 1:
            if not .01 <= source_clip.duration <= 600:
                self.project.warning(tr, "m_ExitTime", "loop-duration-outside-runtime-clock-range")
                return
            self.states[name]["duration"] = source_clip.duration
            edge["repeatExit"] = True
        if start:
            edge["startSeconds"] = start
        self.edges.append(dict(edge, conditions=tests))
        self.compiled["stateTransitions"].add(tr.source_id)

    def graph(self):
        initial = self.route(self.root, False)
        for sid, (mid, refs) in self.source.items():
            for tr in refs:
                self.edge(sid, mid, tr)
        for name, alternatives in list(self.timed.items()):
            if len(alternatives) == 1:
                self.timed[name] = alternatives[0]
                continue
            # The native timeline accepts one edge per state. Typed edges with
            # unconditional predicates retain every competing authored boundary.
            del self.timed[name]
            for edge, tr in alternatives:
                self.fallback(name, edge["to"], afterSeconds=edge["afterSeconds"],
                              blendSeconds=edge["blendSeconds"], startSeconds=edge["startSeconds"])
                self.compiled["stateTransitions"].add(tr.source_id)
        for name, clone in self.restarts.items():
            self.states[clone] = dict(self.states[name], name=clone)
            self.edges.extend([dict(edge, **{"from": clone},
                                    to=name if edge["to"] == clone else edge["to"])
                               for edge in self.edges if edge["from"] == name])
            if name in self.timed:
                edge, tr = self.timed[name]
                self.timed[clone] = dict(edge, **{"from": clone}), tr
        doc = {"schemaVersion": 6, "parameters": self.params, "initial": initial,
               "states": list(self.states.values()), "transitions": self.edges}
        if len(self.states) > 4096 or len(self.edges) > 4096 or len(self.params) > 128:
            raise ValueError("Expanded controller exceeds the native graph budget")
        if self.timed:
            complete = set()
            for start in self.timed:
                node, chain = start, set()
                while node in self.timed and node not in complete:
                    if node in chain:
                        raise ValueError("Cyclic timed transitions require a runtime loop policy")
                    chain.add(node)
                    node = self.timed[node][0]["to"]
                complete.update(chain)
            doc["timeline"] = [edge for edge, tr in self.timed.values()]
            self.compiled["stateTransitions"].update(tr.source_id for edge, tr in self.timed.values())
        return doc


def _counts(source, compiled):
    return {key: {"total": len(source[key]), "compiled": len(compiled[key] & source[key])} for key in KINDS}


def compile_layers(project, obj, motion):
    docs = project.objects(obj.path)
    params = parameters(obj)
    graphs, layers = [], []
    compiled = defaultdict(set)
    for layer in obj.data["m_AnimatorLayers"]:
        root = local(layer["m_StateMachine"])
        builder = Layer(project, docs, root, params, motion)
        graph = builder.graph()
        used = {c.index: c for c in builder.clips.values()}
        event_tracks = [{"clip": c.index, "duration": c.duration, "events": c.events}
                        for c in used.values() if c.events]
        mask = []
        if local(layer.get("m_Mask")) != "0":
            ref = layer["m_Mask"]
            avatar = external(project, ref, "AvatarMask") if ref.get("guid") else docs[local(ref)]
            mask = [{"path": v["m_Path"], "weight": float(v["m_Weight"])} for v in avatar.data.get("m_Elements", [])]
        graphs.append({"name": layer["m_Name"], "weight": float(layer.get("m_DefaultWeight", 1)),
                       "mode": "additive" if layer.get("m_BlendingMode") == "1" else "override",
                       "mask": mask, "graph": graph, "eventTracks": event_tracks})
        layers.append({"name": layer["m_Name"], "runtimeStates": len(graph["states"]),
                       "runtimeEdges": len(graph["transitions"]) + len(graph.get("timeline", [])),
                       **_counts(builder.declared, builder.compiled)})
        for key in KINDS:
            compiled[key].update(builder.compiled[key])
    if not graphs:
        raise ValueError("AnimatorController has no layers")
    source = {key: {sid for sid, o in docs.items() if o.kind == kind} for key, kind in KINDS.items()}
    counts = _counts(source, compiled)
    counts["states"]["withoutMotion"] = sum(local(docs[sid].data.get("m_Motion")) == "0" for sid in source["states"])
    missing = {key: sorted(source[key] - compiled[key]) for key in KINDS if source[key] - compiled[key]}
    return graphs, {"source": project.relative(obj.path), "fileID": obj.source_id, "layers": layers,
                    "uncompiled": missing, **counts}
