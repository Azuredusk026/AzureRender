"""Compile controller states and the authored keys of bound Unity animation clips."""
from dataclasses import dataclass, field
from bisect import bisect_left
import math
import numpy as np

from unity_clip_bindings import AnimationPaths, Channel, idle_binding, renderer_bindings
from unity_mesh import position, rotation, vector
from unity_source import component, external, local, write_json
from unity_skin import Palette


def append_humanoid_summary(summary, track):
    """Keep detailed tracks for small clips and compact large clips."""
    if isinstance(summary, list):
        summary.append(track)
        if len(summary) <= 32:
            return summary
        compact = {"trackCount": 0, "keyCount": 0,
                   "start": track["start"], "end": track["end"],
                   "minimum": track["minimum"], "maximum": track["maximum"]}
        for item in summary:
            compact["trackCount"] += 1
            compact["keyCount"] += item["keyCount"]
            compact["start"] = min(compact["start"], item["start"])
            compact["end"] = max(compact["end"], item["end"])
            compact["minimum"] = min(compact["minimum"], item["minimum"])
            compact["maximum"] = max(compact["maximum"], item["maximum"])
        return compact
    summary["trackCount"] += 1
    summary["keyCount"] += track["keyCount"]
    summary["start"] = min(summary["start"], track["start"])
    summary["end"] = max(summary["end"], track["end"])
    summary["minimum"] = min(summary["minimum"], track["minimum"])
    summary["maximum"] = max(summary["maximum"], track["maximum"])
    return summary


def quantize_authored_times(rows):
    """Quantize curve times to native float32 and keep the last authored key.

    Unity stores animation times as single-precision values at runtime.  Text
    assets can contain distinct decimal values that land in the same native
    bucket.  Preserve the source order and let the last authored key define
    that bucket, matching Unity's overwrite semantics.
    """
    result = []
    previous = None
    for time, incoming, value, outgoing in rows:
        native = np.float32(time)
        if not np.isfinite(native) or native < 0:
            raise ValueError("Invalid clip time")
        native = float(native)
        if previous is not None and native < previous:
            raise ValueError("Curve keys require nondecreasing float32 times")
        row = (native, incoming, value, outgoing)
        if result and native == previous:
            result[-1] = row
        else:
            result.append(row)
            previous = native
    return result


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
    if not result or any(b[0] < a[0] for a, b in zip(result, result[1:])):
        raise ValueError("Curve keys require nondecreasing authored times")
    return quantize_authored_times(result)


def muscle_keys(curve):
    """Convert scalar keys together, keeping one entire row per native time."""
    points = curve.get("m_Curve", [])
    if not points:
        raise ValueError("Empty Humanoid curve")
    if any(int(p.get("weightedMode", 0)) for p in points):
        raise ValueError("Weighted Unity tangents require rational curve conversion")
    try:
        rows = np.array([(p["time"], p["inSlope"], p["value"], p["outSlope"]) for p in points], dtype=float)
    except ValueError:
        return np.asarray([(t, i[0], v[0], o[0]) for t, i, v, o in keys(curve, 1)])
    if not np.isfinite(rows[:, (0, 2)]).all() or np.isnan(rows).any() or rows[0, 0] < 0:
        raise ValueError("Invalid Humanoid curve values or times")
    if np.any(rows[1:, 0] < rows[:-1, 0]):
        raise ValueError("Curve keys require nondecreasing authored times")
    rows[:, 0] = rows[:, 0].astype("<f4")
    if not np.isfinite(rows[-1, 0]):
        raise ValueError("Invalid clip time")
    if np.any(rows[1:, 0] == rows[:-1, 0]):
        rows = rows[np.r_[rows[:-1, 0] != rows[1:, 0], True]]
    return rows


def channel(node, target, rows):
    rows = quantize_authored_times(rows)
    times = [k[0] for k in rows]
    if not all(math.isfinite(t) and t >= 0 for t in times):
        raise ValueError("Invalid clip time")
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
    speed: float = 1.
    humanoid: list = field(default_factory=list)

    def retime(self, speed):
        self.speed = speed
        self.duration /= speed
        for track in self.transforms:
            track.retime(speed)
        if isinstance(self.humanoid, list):
            for track in self.humanoid:
                track["start"] /= speed
                track["end"] /= speed
        elif self.humanoid:
            self.humanoid["start"] /= speed
            self.humanoid["end"] /= speed
        for event in self.events:
            event["seconds"] = event["sourceSeconds"] / speed

    def write(self, model, mesh_nodes, idle):
        animation = {"name": self.name, "channels": [], "samplers": []}
        if self.humanoid:
            extension = {"schemaVersion": 1}
            if isinstance(self.humanoid, list):
                extension["tracks"] = self.humanoid
            else:
                extension["summary"] = self.humanoid
            animation["extras"] = {"azureHumanoid": extension}
        for track in self.transforms:
            track.write(model, animation)
        for mesh_node in mesh_nodes:
            if mesh_node not in self.morphs:
                continue
            # Keep source references until the owning model needs its dense weight sampler.
            curves = {slot: keys(source, 1) for slot, source in self.morphs[mesh_node].items()}
            node = model.data["nodes"][mesh_node]
            defaults = node.get("weights") or model.data["meshes"][node["mesh"]]["weights"]
            merged = merge_scalars(curves, [v*100 for v in defaults])
            values = [(t, i*.01, v*.01, o*.01) for t,i,v,o in merged]
            weights = channel(mesh_node, "weights", values).retime(self.speed)
            if self.pad_weights:
                weights.cover_clock(self.duration)
            weights.write(model, animation)
        if not animation["channels"]:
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


def clip(model, obj, paths, bindings, index, project, avatar=None):
    data = obj.data
    if not isinstance(paths, AnimationPaths):
        paths = AnimationPaths(paths)
    warning_start = len(project.warnings)
    tracks = []
    explicit = set()
    for field, target, sign in (("m_PositionCurves", "translation", [1,1,-1]),
                                 ("m_RotationCurves", "rotation", [-1,-1,1,1]),
                                 ("m_ScaleCurves", "scale", [1,1,1])):
        for row in data.get(field, []):
            path = paths.resolve(row.get("path", ""))
            if path not in paths:
                project.warning(obj, path, "unresolved-animation-node")
                continue
            explicit.add((paths[path], target))
            converted = [(t, i*sign, v*sign, o*sign) for t,i,v,o in keys(row["curve"], len(sign))]
            tracks.append(channel(paths[path], target, converted))
    for row in data.get("m_EulerCurves", []):
        path = paths.resolve(row.get("path", ""))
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
    humanoid = []
    muscles = {}
    duration = 0.
    transforms = {}
    properties = {"m_LocalPosition": ("translation", [1,1,-1]), "m_LocalScale": ("scale", [1,1,1]),
                  "m_LocalRotation": ("rotation", [-1,-1,1,1])}
    for row in data.get("m_FloatCurves", []):
        path, attr = paths.resolve(row.get("path", "")), row.get("attribute", "")
        name = attr.removeprefix("blendShape.")
        mesh_node = paths.get(path)
        mesh_node = paths.mesh_nodes.get(mesh_node, mesh_node)
        slots = bindings.get(mesh_node, {})
        if attr == "m_Enabled" and row.get("classID") in ("23", "25", "137") and mesh_node in bindings:
            if (mesh_node, "opacity") in explicit:
                raise ValueError("Duplicate renderer visibility channel " + path)
            explicit.add((mesh_node, "opacity"))
            rows = keys(row["curve"], 1)
            values = np.asarray([r[2] for r in rows], dtype="<f4")
            if not np.isfinite(values).all() or values.min() < 0 or values.max() > 1:
                raise ValueError("Expected boolean renderer visibility on " + path)
            # Exported curves can carry near-zero values on a disabled frame.
            tracks.append(Channel(mesh_node, "opacity", [r[0] for r in rows], (values >= .5).astype("<f4"), "STEP"))
            continue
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
        if str(row.get("classID", "")) == "95":
            # An Avatar stores a normalized centre of mass. Only direct
            # transform rigs interpret root curves in the Animator's space.
            root_properties = {"RootT": ("translation", [1, 1, -1]),
                               "RootQ": ("rotation", [-1, -1, 1, 1])}
            prefix, _, axis = attr.rpartition(".")
            if avatar is None and prefix in root_properties and len(axis) == 1 and axis in "xyzw" and path in paths:
                target, signs = root_properties[prefix]
                component = "xyzw".index(axis)
                if component >= len(signs):
                    raise ValueError(f"Invalid Humanoid root channel {attr}")
                node = paths[path]
                if node is not None:
                    axes = transforms.setdefault((node, target), {})
                    if component in axes or (node, target) in explicit:
                        raise ValueError(f"Duplicate animation property {path}/{attr}")
                    sign = signs[component]
                    axes[component] = [(t, i*sign, v*sign, o*sign) for t,i,v,o in keys(row["curve"], 1)]
                    continue
            source_rows = muscle_keys(row.get("curve", {}))
            if avatar is not None:
                if attr in muscles:
                    raise ValueError("Duplicate Humanoid property " + attr)
                muscles[attr] = source_rows
            values = source_rows[:, 2]
            humanoid = append_humanoid_summary(humanoid, {
                "attribute": str(attr), "path": path or "", "keyCount": len(source_rows),
                "start": float(source_rows[0, 0]), "end": float(source_rows[-1, 0]),
                "minimum": float(values.min()), "maximum": float(values.max())})
            duration = max(duration, float(source_rows[-1, 0]))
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
    if muscles:
        for track in avatar.bake(obj, muscles, project):
            if (track.node, track.target) in explicit or (track.node, track.target) in transforms:
                raise ValueError("Humanoid and explicit curves target the same bone channel")
            tracks.append(track)
    for (node,target), channels in transforms.items():
        base = {"translation": [0,0,0], "scale": [1,1,1], "rotation": [0,0,0,1]}[target]
        defaults = model.data["nodes"][node].get(target,base)
        merged = merge_scalars(channels, defaults)
        tracks.append(channel(node, target, merged))
    for field in ("m_PPtrCurves","m_CompressedRotationCurves"):
        if data.get(field):
            project.warning(obj, field, "unsupported-animation-track")
    settings = data.get("m_AnimationClipSettings", {})
    if not tracks and not curves:
        duration = float(settings.get("m_StopTime", 0))
        if project.strict or not 0 < duration < math.inf or float(settings.get("m_StartTime", 0)) != 0:
            problems = [f"{item['field']} ({item['reason']})" for item in project.warnings[warning_start:]]
            detail = ": " + ", ".join(problems) if problems else ""
            raise ValueError(f"No bound authored curves for {project.relative(obj.path)}{detail}")
        # A missing path cannot be guessed from another rig. Preserve the authored
        # time range and events, explicitly excluding this clip from bound coverage.
        project.warning(obj, "m_AnimationClipSettings", "clock-only-clip")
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
                        shared and not tracks, clip_events(obj, duration, project), humanoid=humanoid)


def prepare_controller(compiler, animator, model, paths, bindings, avatar=None):
    from unity_clip_batch import clip_batch, merge
    from unity_controller import compile_layers
    project = compiler.project
    obj = external(project, compiler.resource_ref(animator.data["m_Controller"]), "AnimatorController")
    docs = project.objects(obj.path)
    clips, records = {}, []

    def motion(state):
        ref = state.data.get("m_Motion", {})
        if not ref.get("guid") and local(ref) in docs:
            ref = project.reference(docs[local(ref)])
        speed = float(state.data.get("m_Speed", 1.))
        if not math.isfinite(speed) or speed <= 0:
            raise ValueError("Expected a positive, finite state speed at " + state.source_id)
        key = ref.get("guid"), local(ref), speed
        if key not in clips:
            if local(ref) == "0":
                clips[key] = CompiledClip(len(clips), "Empty Motion", 1./speed, False, [], {}, False, [])
            else:
                path, file_id = project.resolve(ref), local(ref)
                try:
                    if key in pending:
                        result = merge(pending.pop(key), project, avatar, len(clips))
                    else:
                        source = external(project, ref, "AnimationClip")
                        result = clip(model, source, paths, bindings, len(clips), project, avatar)
                except ValueError as error:
                    raise ValueError(f"{project.relative(path)}#{file_id}: {error}") from error
                result.retime(speed)
                clips[key] = result
                records.append({"source": project.relative(path), "fileID": file_id,
                                "index": result.index, "duration": result.duration, "loop": result.loop, "speed": speed,
                                "bound": bool(result.transforms or result.morphs)})
                if path.suffix == ".anim":
                    project.cache.pop(path, None)
        return clips[key]

    with clip_batch(project, obj, docs, paths, bindings, avatar) as pending:
        graphs, report = compile_layers(project, obj, motion)
    unique = {(row["source"], row["fileID"]): row["bound"] for row in records}
    report.update(animator=animator.source_id, motions=records,
                  clips={"total": len(unique), "bound": sum(unique.values())})
    compiler.controller_coverage.append(report)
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
    return write_clips(model, [indices[renderer_key]], prepared)


def write_clips(model, mesh_nodes, prepared):
    obj, graphs, clips = prepared
    idle = idle_binding(model, mesh_nodes[0], clips)
    for imported in clips:
        imported.write(model, mesh_nodes, idle)
    layers = []
    for layer in graphs:
        used = dict.fromkeys(state["clip"] for state in layer["graph"]["states"])
        channels = [{"clip": i, "node": mesh_node, "targets": sorted(clips[i].morphs[mesh_node])}
                    for i in used for mesh_node in mesh_nodes if mesh_node in clips[i].morphs]
        layers.append(dict(layer, morphChannels=channels))
    return obj, layers


def animator_for(compiler, renderer_key):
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
    return parent, animator


def bind(compiler, renderer_key, model, renderer, mesh_obj, shape_names):
    parent, animator = animator_for(compiler, renderer_key)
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
    indices, paths = hierarchy(compiler, model, parent, bool(animator or bones))
    palette = Palette(model, indices)
    palette.attach(renderer_key, renderer, mesh_obj, 0, shape_names)
    palette.finish()
    if not animator or local(animator.data.get("m_Controller")) == "0":
        return parent, None
    obj, layers = controller(compiler, animator, model, parent, paths, indices, renderer_key, shape_names)
    return parent, write_graph(compiler, animator, model, paths, renderer_key, obj, layers)


def hierarchy(compiler, model, parent, subtree=True):
    indices, paths = {}, {}
    def add(key, path):
        tr = compiler.transforms[key].data
        name = compiler.objects[local(tr["m_GameObject"])].data.get("m_Name",key)
        idx = len(model.data["nodes"])
        indices[key] = idx
        if path in paths:
            # Duplicate sibling names are legal. Never silently bind a track
            # to the first or last match. Keep both nodes for fileID skins.
            paths[path] = None
        else:
            paths[path] = idx
        node = {"name":name}
        if key != parent:
            node.update(translation=position(tr["m_LocalPosition"]),rotation=rotation(tr["m_LocalRotation"]),
                        scale=vector(tr["m_LocalScale"],"xyz"))
        model.data["nodes"].append(node)
        if subtree:
            for child in compiler.children[key]:
                child_tr = compiler.transforms[child].data
                child_name = compiler.objects[local(child_tr["m_GameObject"])].data["m_Name"]
                idx2 = add(child, (path+"/" if path else "")+child_name)
                node.setdefault("children",[]).append(idx2)
        return idx
    add(parent,"")
    return indices, AnimationPaths(paths)


def bind_avatar(compiler, parent, animator, model, renderers):
    from unity_humanoid import AvatarRig
    indices, paths = hierarchy(compiler, model, parent)
    palette = Palette(model, indices)
    bindings = {}
    for i, (key, renderer, mesh_obj, shapes, visible) in enumerate(renderers):
        node = palette.attach(key, renderer, mesh_obj, i, shapes, visible, separate=True)
        paths.mesh_nodes[indices[key]] = node
        slots = {}
        for slot, name in enumerate(shapes):
            slots[name] = slot if name not in slots else None
        bindings[node] = slots
    palette.finish()
    avatar = AvatarRig(compiler, animator, model, paths)
    prepared = prepare_controller(compiler, animator, model, paths, bindings, avatar)
    obj, layers = write_clips(model, list(bindings), prepared)
    avatar.report.update(renderers=len(bindings), resource="mesh-" + parent)
    return write_graph(compiler, animator, model, paths, parent, obj, layers), list(bindings)


def write_graph(compiler, animator, model, paths, renderer_key, obj, layers):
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
    return component("azure.animator", {"asset":"assets:/"+filename,"state":graph["initial"],
                             "enabled":animator.data.get("m_Enabled","1")!="0"},4)
