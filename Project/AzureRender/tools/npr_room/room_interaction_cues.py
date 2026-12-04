"""Resolve and sample source Room interaction animations."""

from collections import Counter
from pathlib import Path
import math

from tools.npr_room.build_story_desk_room import euler_xyz
from tools.npr_room.reference_inventory import META_GUID, digest
from tools.npr_room.skinned_mesh_export import UnityScene, sample_shape


def source_states(root, name, states):
    controller = root / "Assets/AnimatorController" / (name + ".controller")
    documents = UnityScene(controller)
    by_name = {}
    for identity, (kind, *_) in documents.documents.items():
        if kind == 1102:
            row = documents.read(identity)
            if row["m_Name"] in states:
                if row["m_Name"] in by_name or row["m_Motion"]["fileID"] != 7400000:
                    raise ValueError(f"Ambiguous source state: {row['m_Name']}")
                by_name[row["m_Name"]] = row["m_Motion"]["guid"]
    if set(by_name) != set(states):
        raise ValueError(f"Unresolved states in {controller}: {set(states) - by_name.keys()}")
    expected = set(by_name.values())
    clips = {}
    for sidecar in (root / "Assets/AnimationClip").glob("*.anim.meta"):
        match = META_GUID.search(sidecar.read_text(encoding="utf-8-sig"))
        if match and match[1] in expected:
            if match[1] in clips:
                raise ValueError(f"Ambiguous source clip: {match[1]}")
            clips[match[1]] = sidecar.with_suffix("")
    return {state: clips[guid] for state, guid in by_name.items()}


def vector_curve(binding, axes):
    keys = binding["curve"]["m_Curve"]
    times = [key["time"] for key in keys]
    if not keys or times[0] != 0 or any(key["weightedMode"] for key in keys):
        raise ValueError("Expected unweighted source vector keys beginning at zero")
    if any(a >= b for a, b in zip(times, times[1:])):
        raise ValueError("Source vector keys must increase")
    return tuple((times, [key["value"][axis] for key in keys],
                  [(float(key["inSlope"][axis]), float(key["outSlope"][axis]))
                   for key in keys]) for axis in axes)


def serialize_curve_keys(binding, axes):
    def slopes(key, field):
        values = [float(key[field][axis]) for axis in axes]
        if any(math.isnan(value) for value in values):
            raise ValueError("An authored curve contains a NaN tangent")
        return [str(value) if math.isinf(value) else value for value in values]

    vector_curve(binding, axes)
    return [[key["time"], [key["value"][axis] for axis in axes],
             slopes(key, "inSlope"), slopes(key, "outSlope")] for key in binding["curve"]["m_Curve"]]


def authored_transform(path, mappings, loop):
    document = UnityScene(path).read(7400000)
    settings = document["m_AnimationClipSettings"]
    if settings["m_StartTime"] != 0 or settings["m_StopTime"] <= 0 or loop != bool(settings["m_LoopTime"]):
        raise ValueError(f"Unsupported authored interaction timing: {path}")
    channels = {"translation": ("m_PositionCurves", "xyz"), "rotation": ("m_RotationCurves", "xyzw"),
                "scale": ("m_ScaleCurves", "xyz")}
    targets = {}
    for mapping in mappings:
        field = mapping["channel"]
        source, axes = channels[field]
        binding, = (row for row in document[source] if row["path"] == mapping["sourcePath"])
        keys = serialize_curve_keys(binding, axes)
        assert len(keys) == mapping["authoredKeys"], mapping
        targets.setdefault(mapping["nativeNode"], {})[field] = keys
    return {"authored": True, "seconds": settings["m_StopTime"], "loop": loop, "targets": targets}


def sampled_transforms(path, targets):
    clip = UnityScene(path).read(7400000)
    settings = clip["m_AnimationClipSettings"]
    if (settings["m_StartTime"] != 0 or settings["m_StopTime"] <= 0
            or any(clip.get(key) for key in ("m_EulerCurves", "m_PPtrCurves", "m_FloatCurves"))):
        raise ValueError(f"Unsupported rigid interaction clip: {path}")
    seconds = settings["m_StopTime"]
    times = [min(i / 60, seconds) for i in range(math.ceil(seconds * 60 - 1e-5) + 1)]
    if not math.isclose(times[-1], seconds, abs_tol=1e-7):
        times.append(seconds)
    else:
        times[-1] = seconds
    result = {}
    for source, target in targets.items():
        fields = result.setdefault(target, {})
        for kind, output, axes in (
            ("Position", "translation", "xyz"),
            ("Rotation", "rotation", "xyzw"),
            ("Scale", "scale", "xyz"),
        ):
            entries = [row for row in clip.get(f"m_{kind}Curves", ()) if row["path"] == source]
            if not entries:
                continue
            binding, = entries
            data = vector_curve(binding, axes)
            samples = [[sample_shape(*curve, at) for curve in data] for at in times]
            if kind == "Rotation":
                samples = [euler_xyz(dict(zip(axes, value, strict=True))) for value in samples]
                for left, right in zip(samples, samples[1:]):
                    for axis in range(3):
                        right[axis] = left[axis] + (right[axis] - left[axis] + 180) % 360 - 180
            elif kind == "Position":
                for sample in samples:
                    sample[2] *= -1
            fields[output] = samples
        if not fields:
            raise ValueError(f"Source transform {source} has no track in {path}")
    return {"times": times, "targets": result, "loop": bool(settings["m_LoopTime"]),
            "sourceSHA256": digest(path)}


def compact_motion(clip):
    alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
    encoded = {}
    for node, channels in clip["targets"].items():
        packed = encoded[node] = {}
        for field, samples in channels.items():
            error = .015 if field == "rotation" else .00005
            axes = packed[field] = []
            for values in zip(*samples, strict=True):
                minimum, maximum = min(values), max(values)
                span = maximum - minimum
                if span == 0:
                    axes.append(minimum)
                    continue
                width = 2 if span <= 2 * error * 4095 else 3
                levels = 64 ** width - 1
                step = span / levels
                if step / 2 > error:
                    raise ValueError(f"Interaction range exceeds the sampling precision for {node}/{field}")
                codes = [round((value - minimum) / step) for value in values]
                first = next(i for i, value in enumerate(codes) if value != codes[0]) - 1
                last = next(i for i in range(len(codes) - 1, -1, -1) if codes[i] != codes[-1]) + 1
                symbols = "".join(alphabet[value >> (6 * i) & 63]
                                  for value in codes[first:last + 1] for i in range(width - 1, -1, -1))
                axes.append([minimum, step, symbols, width, first + 1, last + 1])
    return {"seconds":clip["times"][-1], "count":len(clip["times"]),
            "loop":clip["loop"], "targets":encoded}


def event_partition(tracks, classes, confirmed):
    result = []
    seen = set()
    for track in tracks:
        for row in track["events"]:
            identity = (row["source"], row["ordinal"])
            if identity in seen:
                raise ValueError(f"Duplicate source event: {identity}")
            seen.add(identity)
            classification = classes[row["name"]]
            if classification == "bound" and identity in confirmed:
                classification = "effect-confirmed"
            elif classification == "bound":
                classification = "bound-effect-unverified"
            result.append({**row, "clip": track["clip"], "classification": classification})
    if not confirmed <= seen:
        raise ValueError("Observed effect does not identify a source event")
    return result, dict(Counter(row["classification"] for row in result))
