"""Compile controller states and the authored keys of bound Unity animation clips."""
from dataclasses import dataclass
from bisect import bisect_left
import math
import numpy as np

from unity_clip_bindings import Channel, idle_binding, renderer_bindings
from unity_mesh import position, rotation, vector
from unity_source import component, external, local, write_json


def keys(curve, width):
    result = []
    for key in curve.get("m_Curve", []):
        if int(key.get("weightedMode", 0)):
            raise ValueError("Weighted Unity tangents require rational curve conversion")
        def value(name):
            v = key[name]
            fields = [v] if width == 1 else [v.get(axis,0) for axis in "xyzw"[:width]]
            return np.array([float(str(number).lower().replace(".inf","inf")) for number in fields])
        result.append((float(key["time"]), value("inSlope"), value("value"), value("outSlope")))
    if not result or any(b[0] <= a[0] for a, b in zip(result, result[1:])):
        raise ValueError("Curve keys require strictly increasing times")
    return result


def channel(node, target, rows):
    times = [k[0] for k in rows]
    if not all(math.isfinite(t) and t >= 0 for t in times):
        raise ValueError("Invalid clip time")
    if len(set(np.float32(times))) != len(times):
        raise ValueError("Clip key times collapse at native float precision")
    modes = [np.isinf(a[3]) | np.isinf(b[1]) for a,b in zip(rows,rows[1:])]
    step = bool(modes) and np.all(modes)
    if modes and np.any(modes) and not step:
        tracks = {axis: [(t,i[axis:axis+1],v[axis:axis+1],o[axis:axis+1]) for t,i,v,o in rows]
                  for axis in range(len(rows[0][2]))}
        rows = merge_scalars(tracks, rows[0][2])
        times = [k[0] for k in rows]
    if not step:
        rows = [(t,np.where(np.isinf(i),0,i),v,np.where(np.isinf(o),0,o)) for t,i,v,o in rows]
    values = [row[2] for row in rows] if step else [v for _, incoming, val, outgoing in rows for v in (incoming,val,outgoing)]
    return Channel(node, target, times, np.asarray(values, dtype="<f4"), "STEP" if step else "CUBICSPLINE")


def interpolate(rows, t):
    if t < rows[0][0] or t > rows[-1][0]:
        value = rows[0 if t < rows[0][0] else -1][2][0]
        return (0, value, 0)
    index = bisect_left(rows,t,key=lambda row: row[0])
    time,ins,val,out = rows[index]
    if t == time:
        return ins[0], val[0], out[0]
    start, _, y0, m0 = rows[index-1]
    dt = time-start
    u = (t-start)/dt
    y0, y1, m0, m1 = y0[0], val[0], m0[0], ins[0]
    if math.isinf(m0) or math.isinf(m1):
        return 0,y0,0
    y = (2*u**3-3*u*u+1)*y0+(u**3-2*u*u+u)*dt*m0+(-2*u**3+3*u*u)*y1+(u**3-u*u)*dt*m1
    d = (6*u*u-6*u)*(y0-y1)/dt+(3*u*u-4*u+1)*m0+(3*u*u-2*u)*m1
    return d,y,d


def protect_steps(rows):
    result = []
    for j,(time, incoming, val, outgoing) in enumerate(rows):
        before = j > 0 and (np.isinf(rows[j-1][3][0]) or np.isinf(incoming[0]))
        after = j+1 < len(rows) and (np.isinf(outgoing[0]) or np.isinf(rows[j+1][1][0]))
        if before and rows[j-1][2][0] != val[0]:
            guard = float(np.nextafter(np.float32(time), np.float32(-np.inf)))
            if guard > np.float32(rows[j-1][0]):
                result.append((guard,np.zeros(1),rows[j-1][2],np.zeros(1)))
        result.append((time, np.zeros(1) if before or np.isinf(incoming[0]) else incoming,
                       val, np.zeros(1) if after or np.isinf(outgoing[0]) else outgoing))
    return result


def merge_scalars(channels, defaults):
    channels = {index:protect_steps(track) for index,track in channels.items()}
    times = sorted({k[0] for track in channels.values() for k in track})
    values = []
    for t in times:
        triples = []
        for index, default in enumerate(defaults):
            track = channels.get(index)
            if track is None:
                triples.append((0,default,0))
                continue
            incoming,value,outgoing = interpolate(track,t)
            # Independently keyed components hold before the first and after the last key.
            if t == track[0][0] and t != times[0]:
                incoming = 0
            if t == track[-1][0] and t != times[-1]:
                outgoing = 0
            triples.append((incoming,value,outgoing))
        values.append((t, *(np.array(c) for c in zip(*triples))))
    return values


def euler_channel(node, curve):
    rows = keys(curve,3)
    order = int(curve.get("m_RotationOrder", 4))
    if not 0 <= order < 6:
        raise ValueError("Unsupported Unity Euler rotation order")
    axes = ("xyz","xzy","yzx","yxz","zxy","zyx")[order]
    tracks = [protect_steps([(t,i[a:a+1],v[a:a+1],o[a:a+1]) for t,i,v,o in rows]) for a in range(3)]
    source_times = sorted({row[0] for track in tracks for row in track})
    def sample(t):
        angles = np.array([interpolate(track,t)[1] for track in tracks])
        if not np.isfinite(angles).all():
            raise ValueError("Nonfinite Unity Euler angle")
        q = np.array([0.,0.,0.,1.])
        for axis in axes:
            k = "xyz".index(axis)
            angle = math.radians(angles[k])/2
            v = np.zeros(3)
            v[k] = math.sin(angle)
            w = math.cos(angle)
            q = np.r_[w*q[:3]+q[3]*v+np.cross(v,q[:3]),w*q[3]-np.dot(v,q[:3])]
        return angles,q*np.array([-1,-1,1,1])
    def linear(a,b,u):
        dot = np.dot(a,b)
        b = b if dot >= 0 else -b
        arc = math.acos(min(1.,abs(dot)))
        if arc < 1e-6:
            return a
        return (math.sin((1-u)*arc)*a+math.sin(u*arc)*b)/math.sin(arc)
    output = {}
    def subdivide(t0,p0,t1,p1,depth):
        mid = float(np.float32((t0+t1)/2))
        if not np.float32(t0) < np.float32(mid) < np.float32(t1):
            return
        middle = sample(mid)
        split = np.any(np.abs(p1[0]-p0[0]) > 90)
        for u in (.25,.5,.75):
            at = sample(t0+(t1-t0)*u)
            alignment = abs(np.dot(at[1],linear(p0[1],p1[1],u)))
            split |= alignment < math.cos(math.radians(.08)/2)
        if split:
            if depth >= 20 or len(output) >= 100000:
                raise ValueError("Euler resampling exceeds the clip budget")
            output[mid] = middle[1]
            subdivide(t0,p0,mid,middle,depth+1)
            subdivide(mid,middle,t1,p1,depth+1)
    previous = None
    for t in source_times:
        current = sample(t)
        output[t] = current[1]
        if previous is not None:
            subdivide(previous[0],previous[1],t,current,0)
        previous = t,current
    times = sorted(output)
    if times[0] < 0 or len(set(np.float32(times))) != len(times):
        raise ValueError("Invalid native Euler animation timestamps")
    quats = [output[t] for t in times]
    for i in range(1,len(quats)):
        if np.dot(quats[i-1],quats[i]) < 0:
            quats[i] = -quats[i]
    return Channel(node, "rotation", times, np.asarray(quats, dtype="<f4"), "LINEAR")


@dataclass
class CompiledClip:
    index: int
    name: str
    duration: float
    loop: bool
    transforms: list[Channel]
    morphs: dict[int, dict[int, dict]]  # glTF node -> target slot -> source curve
    pad_weights: bool
    events: list

    def write(self, model, mesh_node, idle):
        animation = {"name": self.name, "channels": [], "samplers": []}
        for track in self.transforms:
            track.write(model, animation)
        if mesh_node in self.morphs:
            # Keep source references until the owning model needs its dense weight sampler.
            curves = {slot: keys(source, 1) for slot, source in self.morphs[mesh_node].items()}
            defaults = model.data["nodes"][mesh_node].get("weights") or model.data["meshes"][0]["weights"]
            merged = merge_scalars(curves, [v*100 for v in defaults])
            values = [(t, i*.01, v*.01, o*.01) for t,i,v,o in merged]
            weights = channel(mesh_node, "weights", values)
            if self.pad_weights:
                weights.cover_clock(self.duration)
            weights.write(model, animation)
        elif not self.transforms:
            node, target, rest = idle
            times = [0., self.duration] if self.duration > 0 else [0.]
            Channel(node, target, times, np.array([rest] * len(times)), "LINEAR").write(model, animation)
        model.data.setdefault("animations", []).append(animation)


def clip_events(obj, duration, project):
    events = []
    previous = -1.
    for ordinal, row in enumerate(obj.data.get("m_Events", [])):
        seconds = float(row["time"])
        name = row.get("functionName", "")
        if not name or not math.isfinite(seconds) or seconds < previous or not 0 <= seconds <= duration:
            raise ValueError("Invalid event name, order or time in " + project.relative(obj.path))
        objref = dict(row.get("objectReferenceParameter", {"fileID": "0"}))
        for field in ("fileID", "type"):
            if field in objref:
                objref[field] = int(objref[field])
        events.append({"name": name, "seconds": seconds, "sourceSeconds": seconds, "ordinal": ordinal,
                       "source": project.relative(obj.path), "data": row.get("data"),
                       "intParameter": int(row.get("intParameter", 0)), "floatParameter": float(row.get("floatParameter", 0)),
                       "objectReferenceParameter": objref, "messageOptions": int(row.get("messageOptions", 0))})
        previous = seconds
    return events


def clip(model, obj, paths, bindings, index, project):
    data = obj.data
    warning_start = len(project.warnings)
    tracks = []
    explicit = set()
    for field, target, sign in (("m_PositionCurves", "translation", [1,1,-1]),
                                 ("m_RotationCurves", "rotation", [-1,-1,1,1]),
                                 ("m_ScaleCurves", "scale", [1,1,1])):
        for row in data.get(field, []):
            path = row.get("path", "")
            if path not in paths:
                project.warning(obj, path, "unresolved-animation-node")
                continue
            explicit.add((paths[path], target))
            converted = [(t, i*sign, v*sign, o*sign) for t,i,v,o in keys(row["curve"], len(sign))]
            tracks.append(channel(paths[path], target, converted))
    for row in data.get("m_EulerCurves", []):
        path = row.get("path", "")
        if path not in paths:
            project.warning(obj,path,"unresolved-animation-node")
            continue
        target = (paths[path],"rotation")
        if target in explicit:
            project.warning(obj,path,"duplicate-euler-and-quaternion-binding")
            continue
        explicit.add(target)
        tracks.append(euler_channel(paths[path], row["curve"]))
    curves = {}
    duration = 0.
    transforms = {}
    properties = {"m_LocalPosition": ("translation", [1,1,-1]), "m_LocalScale": ("scale", [1,1,1]),
                  "m_LocalRotation": ("rotation", [-1,-1,1,1])}
    for row in data.get("m_FloatCurves", []):
        path, attr = row.get("path", ""), row.get("attribute", "")
        name = attr.removeprefix("blendShape.")
        mesh_node = paths.get(path)
        slots = bindings.get(mesh_node, {})
        if attr.startswith("blendShape.") and name in slots and row.get("classID", "137") == "137":
            slot = slots[name]
            local_curves = curves.setdefault(mesh_node, {})
            if slot is None or slot in local_curves:
                raise ValueError(f"Ambiguous animation property {path}/{attr}")
            points = row["curve"].get("m_Curve")
            if not points:
                raise ValueError(f"Empty animation curve {path}/{attr}")
            duration = max(duration, float(points[-1]["time"]))
            local_curves[slot] = row["curve"]
            continue
        prefix, _, axis = attr.rpartition(".")
        if prefix in properties and path in paths and row.get("classID", "4") in ("4", "224"):
            target, signs = properties[prefix]
            if len(axis) == 1 and axis in "xyzw"[:len(signs)]:
                node = paths[path]
                axes = transforms.setdefault((node,target), {})
                component = "xyzw".index(axis)
                if component in axes or (node,target) in explicit:
                    raise ValueError(f"Duplicate animation property {path}/{attr}")
                sign = signs[component]
                axes[component] = [(t,i*sign,v*sign,o*sign) for t,i,v,o in keys(row["curve"],1)]
                continue
        project.warning(obj, path+"."+attr, "unbound-float-curve")
    for (node,target), channels in transforms.items():
        base = {"translation": [0,0,0], "scale": [1,1,1], "rotation": [0,0,0,1]}[target]
        defaults = model.data["nodes"][node].get(target,base)
        merged = merge_scalars(channels, defaults)
        tracks.append(channel(node, target, merged))
    for field in ("m_PPtrCurves","m_CompressedRotationCurves"):
        if data.get(field):
            project.warning(obj, field, "unsupported-animation-track")
    if not tracks and not curves:
        problems = [f"{item['field']} ({item['reason']})" for item in project.warnings[warning_start:]]
        detail = ": " + ", ".join(problems) if problems else ""
        raise ValueError(f"No bound authored curves for {project.relative(obj.path)}{detail}")
    settings = data.get("m_AnimationClipSettings", {})
    duration = max(duration, max((track.times[-1] for track in tracks), default=0.))
    shared = len(bindings) > 1
    if shared:
        if float(settings.get("m_StartTime", 0)) == 0:
            stop = float(settings.get("m_StopTime", 0))
            if not math.isfinite(stop) or stop < 0:
                raise ValueError("Invalid clip stop time in " + project.relative(obj.path))
            duration = max(duration, stop)
        if duration == 0 and data.get("m_Events"):
            raise ValueError("Animation events require a positive duration in " + project.relative(obj.path))
        # All models contain the same Transform subtree, but only their own weights.
        if tracks:
            last = max(tracks, key=lambda track: track.times[-1])
            last.cover_clock(duration, include_start=all(track.times[0] > 0 for track in tracks))
    loop = settings.get("m_LoopTime", "0") == "1"
    return CompiledClip(index, data.get("m_Name", obj.path.stem), duration, loop, tracks, curves,
                        shared and not tracks, clip_events(obj, duration, project))


def hierarchy(docs, root, project):
    rows, names, any_state, entries = [], {}, {}, {}
    visiting = set()

    def visit(machine, prefix, inherited):
        if machine.source_id in visiting or machine.source_id in entries:
            raise ValueError("Duplicate or cyclic nested state machine")
        visiting.add(machine.source_id)
        choices = inherited + machine.data.get("m_AnyStateTransitions", [])
        for ref in machine.data.get("m_ChildStates", []):
            state = docs[local(ref["m_State"])]
            name = prefix + state.data["m_Name"]
            if state.source_id in names or name in names.values():
                raise ValueError("Duplicate compiled state identity: " + name)
            rows.append(state)
            names[state.source_id] = name
            any_state[state.source_id] = choices
        for ref in machine.data.get("m_ChildStateMachines", []):
            child = docs[local(ref["m_StateMachine"])]
            visit(child, prefix + child.data["m_Name"] + "/", choices)
        entry = local(machine.data.get("m_DefaultState"))
        for ref in machine.data.get("m_EntryTransitions", []):
            transition = docs[local(ref)]
            if transition.data.get("m_Conditions"):
                project.warning(transition, "m_EntryTransitions", "conditional-machine-entry-recorded-only")
                continue
            destination = local(transition.data.get("m_DstState"))
            entry = destination if destination != "0" else entries.get(local(transition.data.get("m_DstStateMachine")), "0")
            break
        if machine.data.get("m_StateMachineTransitions"):
            project.warning(machine, "m_StateMachineTransitions", "machine-exit-map-recorded-only")
        entries[machine.source_id] = entry
        visiting.remove(machine.source_id)

    visit(root, "", [])
    return rows, names, any_state, entries


def prepare_controller(compiler, animator, model, paths, bindings):
    project = compiler.project
    obj = external(project, compiler.resource_ref(animator.data["m_Controller"]), "AnimatorController")
    docs = project.objects(obj.path)
    params, graphs, clips = [], [], {}
    kinds = {"1":("float","m_DefaultFloat",float),"3":("int","m_DefaultInt",int),
             "4":("bool","m_DefaultBool",lambda v: bool(int(v))),"9":("trigger","m_DefaultBool",lambda v: False)}
    types = {}
    for row in obj.data.get("m_AnimatorParameters", []):
        kind, field, convert = kinds[row["m_Type"]]
        name = row["m_Name"]
        params.append({"name":name, "type":kind, "default":convert(row.get(field,0))})
        types[name] = kind
    for layer in obj.data["m_AnimatorLayers"]:
        machine = docs[local(layer["m_StateMachine"])]
        states, transitions, lengths, loops, timed, used = [], [], {}, {}, {}, {}
        rows, names, any_state, entries = hierarchy(docs, machine, project)
        for state in rows:
            motion = state.data["m_Motion"]
            if not motion.get("guid") and local(motion) in docs:
                motion = project.reference(docs[local(motion)])
            key = (motion.get("guid"),local(motion))
            if key not in clips:
                source = external(project, motion, "AnimationClip")
                clips[key] = clip(model, source, paths, bindings, len(clips), project)
            imported = clips[key]
            index, duration, loop = imported.index, imported.duration, imported.loop
            used[index] = imported
            name = names[state.source_id]
            states.append({"name":name,"clip":index,"loop":loop})
            lengths[name], loops[name] = duration, loop
            if float(state.data.get("m_Speed",1)) != 1:
                project.warning(state,"m_Speed","unsupported-state-speed")
        state_records = {record["name"]: record for record in states}
        for state in rows:
            name = names[state.source_id]
            refs = any_state[state.source_id] + state.data.get("m_Transitions", [])
            for ref in refs:
                tr = docs[local(ref)]
                if tr.data.get("m_Mute","0") == "1":
                    continue
                destination = local(tr.data.get("m_DstState"))
                if destination == "0":
                    destination = entries.get(local(tr.data.get("m_DstStateMachine")), "0")
                if destination == "0":
                    project.warning(tr, "m_DstState", "state-machine-exit-not-compiled")
                    continue
                has_exit = tr.data.get("m_HasExitTime","0") == "1"
                target = names.get(destination)
                if target not in lengths:
                    project.warning(tr, "m_DstState", "cross-machine-transition-not-compiled")
                    continue
                seconds = float(tr.data.get("m_TransitionDuration", 0))
                if tr.data.get("m_HasFixedDuration", "0") != "1":
                    seconds *= lengths[name]
                start_seconds = float(tr.data.get("m_TransitionOffset", 0))*lengths[target]
                exit_time = float(tr.data.get("m_ExitTime", 1))
                after = exit_time*lengths[name] if has_exit else 0
                if not 0 <= seconds <= 10 or not 0 <= start_seconds <= 600 or not 0 <= after <= 600:
                    project.warning(tr, "m_TransitionDuration", "transition-outside-runtime-clock-range")
                    continue
                if has_exit and not tr.data.get("m_Conditions"):
                    edge = {"from": name, "to": target, "afterSeconds": after, "blendSeconds": seconds,
                            "startSeconds": start_seconds}
                    if name not in timed or after < timed[name]["afterSeconds"]:
                        timed[name] = edge
                    continue
                if not tr.data.get("m_Conditions"):
                    project.warning(tr, "m_Conditions", "unconditional-edge-without-exit-time")
                    continue
                if target == name:
                    if tr.data.get("m_CanTransitionToSelf","0") == "1":
                        project.warning(tr,"m_CanTransitionToSelf","self-transition-not-compiled")
                    continue
                conditions = []
                for cond in tr.data["m_Conditions"]:
                    parameter, mode = cond["m_ConditionEvent"], cond["m_ConditionMode"]
                    op = {"1":"==","2":"==","3":">","4":"<","6":"==","7":"!="}[mode]
                    threshold = float(cond.get("m_EventTreshold",0))
                    value = mode == "1" if mode in ("1","2") else int(threshold) if types[parameter]=="int" else threshold
                    conditions.append({"parameter":parameter,"op":op,"value":value})
                edge = {"from":name, "to":target, "blendSeconds":seconds, "conditions":conditions}
                if has_exit:
                    edge["afterSeconds"] = after
                    if loops[name] and exit_time < 1:
                        if not .01 <= lengths[name] <= 600:
                            project.warning(tr, "m_ExitTime", "loop-duration-outside-runtime-clock-range")
                            continue
                        state_records[name]["duration"] = lengths[name]
                        edge["repeatExit"] = True
                if start_seconds:
                    edge["startSeconds"] = start_seconds
                transitions.append(edge)
        initial = names.get(entries[machine.source_id])
        if initial is None:
            raise ValueError("State machine has no resolvable default state")
        graph = {"schemaVersion":6,"parameters":params,"initial":initial,"states":states,"transitions":transitions}
        if timed:
            complete = set()
            for start in timed:
                state = start
                chain = set()
                while state in timed and state not in complete:
                    if state in chain:
                        raise ValueError("Cyclic timed transitions require a runtime loop policy")
                    chain.add(state)
                    state = timed[state]["to"]
                complete.update(chain)
            graph["timeline"] = list(timed.values())
        event_tracks = [{"clip": c.index, "duration": c.duration, "events": c.events} for c in used.values() if c.events]
        mask = []
        if local(layer.get("m_Mask")) != "0":
            avatar = external(project,layer["m_Mask"],"AvatarMask")
            mask = [{"path":v["m_Path"],"weight":float(v["m_Weight"])} for v in avatar.data.get("m_Elements",[])]
        graphs.append({"name":layer["m_Name"],"weight":float(layer.get("m_DefaultWeight",1)),
                       "mode":"additive" if layer.get("m_BlendingMode","0")=="1" else "override","mask":mask,"graph":graph,
                       "eventTracks":event_tracks})
    if not graphs:
        raise ValueError("AnimatorController has no layers")
    return obj, graphs, list(clips.values())


def controller(compiler, animator, model, parent, paths, indices, renderer_key, shapes):
    # Expanded transform IDs distinguish prefab instances even when the asset is shared.
    # Drop the prepared channels when the last renderer has consumed them.
    pending = getattr(compiler, "_unity_pending_controllers", None)
    if pending is None:
        pending = compiler._unity_pending_controllers = {}
    prepared = pending.pop(renderer_key, None)
    if prepared is None:
        bindings = renderer_bindings(compiler, parent, indices, renderer_key, shapes)
        prepared = prepare_controller(compiler, animator, model, paths, bindings)
        for key, node in indices.items():
            if key != renderer_key and node in bindings:
                pending[key] = prepared
    obj, graphs, clips = prepared
    mesh_node = indices[renderer_key]
    idle = idle_binding(model, mesh_node, clips)
    for imported in clips:
        imported.write(model, mesh_node, idle)
    layers = []
    for layer in graphs:
        used = dict.fromkeys(state["clip"] for state in layer["graph"]["states"])
        channels = [{"clip": i, "node": mesh_node, "targets": sorted(clips[i].morphs[mesh_node])}
                    for i in used if mesh_node in clips[i].morphs]
        layers.append(dict(layer, morphChannels=channels))
    return obj, layers


def bind(compiler, renderer_key, model, renderer, mesh_obj, shape_names):
    parent = renderer_key
    animator = None
    while parent != "0":
        tr = compiler.transforms[parent]
        owner = local(tr.data["m_GameObject"])
        selected = compiler.components[owner].get("Animator", [])
        if selected:
            animator = selected[0]
            break
        parent = local(tr.data.get("m_Father"))
    bones = [local(ref) for ref in renderer.data.get("m_Bones", [])]
    if animator is None:
        parent = renderer_key
        if bones:
            ancestors = set()
            for key in bones:
                if key not in compiler.transforms:
                    raise ValueError("Unresolved skin bone")
            while parent != "0":
                ancestors = {parent}
                for key in bones:
                    while key not in ancestors and key != "0":
                        key = local(compiler.transforms[key].data.get("m_Father"))
                    if key == "0":
                        break
                else:
                    break
                parent = local(compiler.transforms[parent].data.get("m_Father"))
            if parent == "0":
                raise ValueError("Skin and renderer require a common transform root")
    indices, paths = {}, {}
    def add(key, path):
        tr = compiler.transforms[key].data
        name = compiler.objects[local(tr["m_GameObject"])].data.get("m_Name",key)
        idx = len(model.data["nodes"])
        indices[key] = idx
        if path in paths:
            raise ValueError("Ambiguous animation transform path " + path)
        paths[path] = idx
        node = {"name":name}
        if key != parent:
            node.update(translation=position(tr["m_LocalPosition"]),rotation=rotation(tr["m_LocalRotation"]),
                        scale=vector(tr["m_LocalScale"],"xyz"))
        model.data["nodes"].append(node)
        if animator or bones:
            for child in compiler.children[key]:
                child_tr = compiler.transforms[child].data
                child_name = compiler.objects[local(child_tr["m_GameObject"])].data["m_Name"]
                idx2 = add(child, (path+"/" if path else "")+child_name)
                node.setdefault("children",[]).append(idx2)
        return idx
    add(parent,"")
    mesh_node = indices[renderer_key]
    node = model.data["nodes"][mesh_node]
    node["mesh"] = 0
    weights = renderer.data.get("m_BlendShapeWeights", [])
    if weights and shape_names:
        if len(weights) != len(shape_names):
            raise ValueError("Blend shape count mismatches renderer")
        node["weights"] = [float(w)*.01 for w in weights]
    if bones:
        for primitive in model.data["meshes"][0]["primitives"]:
            attrs = primitive["attributes"]
            if "JOINTS_0" not in attrs or "WEIGHTS_0" not in attrs:
                raise ValueError("Skinned renderer requires joint indices and weights")
        mats = []
        for row in mesh_obj.data.get("m_BindPose", []):
            source = np.array([[float(row[f"e{r}{c}"]) for c in range(4)] for r in range(4)])
            flip = np.diag([1,1,-1,1])
            mats.append((flip@source@flip).T.ravel())
        if len(mats) != len(bones):
            raise ValueError("Bind pose and bone count differ")
        model.data["skins"] = [{"joints":[indices[k] for k in bones],"inverseBindMatrices":model.accessor(mats,"MAT4")}]
        node["skin"] = 0
    if not animator or local(animator.data.get("m_Controller")) == "0":
        return parent, None
    obj, layers = controller(compiler, animator, model, parent, paths, indices, renderer_key, shape_names)
    graph = dict(layers[0]["graph"])
    base_events = {row["clip"] for row in layers[0]["eventTracks"]}
    if base_events:
        graph["eventTracks"] = layers[0]["eventTracks"]
    if len(layers) > 1:
        if len(layers) > 8:
            raise ValueError("Animation graph supports at most eight layers including the base")
        graph.update(schemaVersion=7, inertialization={"schemaVersion": 1}, graphLayers=[])
        root_name = model.data["nodes"][0]["name"]
        for layer in layers[1:]:
            nested = {k: v for k, v in layer["graph"].items() if k != "parameters"}
            compiled = {"id": layer["name"], "weight": layer["weight"], "blendMode": layer["mode"], "graph": nested}
            if layer["morphChannels"]:
                compiled["morphChannels"] = layer["morphChannels"]
            if any(row["clip"] not in base_events for row in layer["eventTracks"]):
                compiler.project.warning(obj, "m_Events", "layer-only-event-track-recorded-only")
            if layer["mask"]:
                mask = []
                for item in layer["mask"]:
                    path = item["path"].strip("/")
                    if path not in paths:
                        compiler.project.warning(obj, path, "unresolved-avatar-mask-path")
                        continue
                    mask.append({"path": root_name + ("/" + path if path else ""), "weight": item["weight"]})
                if not mask:
                    raise ValueError("Avatar mask has no bound paths")
                compiled["mask"] = mask
            graph["graphLayers"].append(compiled)
    filename = f"motion-{renderer_key}.json"
    write_json(compiler.output/filename,graph)
    compiler.controllers.append({"asset":"assets:/"+filename,"source":compiler.project.relative(obj.path),"layers":layers})
    return parent, component("azure.animator", {"asset":"assets:/"+filename,"state":graph["initial"],
                             "enabled":animator.data.get("m_Enabled","1")!="0"},4)
