"""Compile a selected Unity loading Canvas and its Animator clips into RML + timed RCSS poses."""
from __future__ import annotations

from collections import defaultdict
from html import escape
from math import isfinite
import re

from unity_animation import keys, interpolate
from unity_source import external, local
from unity_ui import _color, _css_color
from unity_ui_layout import CanvasLayout


def _one(items, label):
    rows = list(items)
    if len(rows) != 1:
        raise ValueError(f"Expected one {label}, got {len(rows)}")
    return rows[0]


def motion_map(docs, triggers):
    motions = defaultdict(list)
    for obj in docs.values():
        if obj.kind != "AnimatorStateTransition":
            continue
        gates = obj.data["m_Conditions"]
        if len(gates) != 1 or str(gates[0]["m_ConditionMode"]) != "1":
            continue
        key = gates[0]["m_ConditionEvent"]
        if key in triggers.values():
            state = docs[local(obj.data["m_DstState"])]
            if state.kind != "AnimatorState" or float(state.data.get("m_Speed", 1)) != 1:
                raise ValueError("Expected a direct loading Animator state")
            motions[key].append(state.data["m_Motion"])
    return {stage: _one(motions[name], name) for stage, name in triggers.items()}


def graphic(data, path, backdrop, resolve):
    tint = data["m_Color"]
    alpha = _color(tint)[3]
    if local(data.get("m_Sprite")) == "0":
        if path != backdrop:
            raise ValueError("Unresolved loading graphic " + path)
        return "", "background-color:" + _css_color(tint, opaque=True) + ";", alpha
    name = resolve(data["m_Sprite"])
    if not name:
        raise ValueError("Missing loading Sprite " + path)
    tag = '<img class="flow-sprite" src="' + escape(name, quote=True) + '" />'
    return tag, "image-color:" + _css_color(tint, opaque=True) + ";", alpha


def _sample_tracks(clip, targets):
    supported = {"m_Color.a", "m_IsActive", "m_AnchoredPosition.x", "m_AnchoredPosition.y"}
    channels, unused = defaultdict(dict), set()
    for kind, axes in (("m_FloatCurves", (None,)), ("m_ScaleCurves", ("sx", "sy", None)),
                       ("m_EulerCurves", (None, None, "angle"))):
        for curve in clip.get(kind, []):
            path = curve["path"]
            if path not in targets:
                unused.add(path)
                continue
            rows = keys(curve["curve"], len(axes))
            for i, axis in enumerate(axes):
                if len(axes) == 1:
                    axis = curve["attribute"]
                    if axis not in supported:
                        raise ValueError("Unsupported UI curve " + axis)
                if not axis:
                    continue
                if axis in channels[path]:
                    raise ValueError("Duplicate UI curve " + axis)
                channels[path][axis] = [(t, v[i:i+1], w[i:i+1], y[i:i+1]) for t, v, w, y in rows]
    if not channels or any(clip.get(k) for k in ("m_RotationCurves", "m_PositionCurves", "m_PPtrCurves")):
        raise ValueError("Unsupported loading animation")
    return channels, sorted(unused)


def _pose(target, values, length):
    if not all(isfinite(n) for n in values.values()):
        raise ValueError("Invalid loading sample")
    alpha = min(1., max(0., values.get("m_Color.a", target["alpha"])))
    if values.get("m_IsActive", 1) < .5:
        alpha = 0.
    result, transform = f"opacity:{alpha:.5f}".rstrip("0").rstrip(".") + ";", []
    for axis, pos, direction in zip("xy", target["position"], (1, -1)):
        value = values.get("m_AnchoredPosition." + axis, pos)
        if abs(value - pos) > .001:
            transform.append(f"translate{axis.upper()}({length(direction * (value - pos))})")
    if "angle" in values:
        transform.append(f'rotate({-values["angle"]:.4f}deg)')
    if "sx" in values:
        sx, sy = (values[k] / initial for k, initial in zip(("sx", "sy"), target["scale"]))
        transform.append(f"scale({sx:.5f},{sy:.5f})")
    if transform:
        result += "transform:" + " ".join(transform) + ";"
    return result


def sample(clip, stage, targets, length, *, root="flow-canvas"):
    if not re.fullmatch("[a-zA-Z][a-zA-Z0-9_-]{0,90}", root):
        raise ValueError("Invalid presentation container")
    seconds = float(clip["m_AnimationClipSettings"]["m_StopTime"])
    fps = float(clip["m_SampleRate"])
    if not 0 < seconds <= 15 or not 1 <= fps <= 120 or not re.fullmatch("[a-zA-Z]+", stage):
        raise ValueError("Invalid splash animation domain")
    frames = max(1, round(seconds * fps))
    tracks, unused = _sample_tracks(clip, targets)
    styles = []
    for index in range(frames + 1):
        t = min(index / fps, seconds) if index != frames else seconds
        rules = []
        for path, channels in tracks.items():
            values = {axis: float(interpolate(rows, t)[1]) for axis, rows in channels.items()}
            target = targets[path]
            pose = _pose(target, values, length)
            rules.append(f'#{root}.{stage}-{index} #{target["id"]}{{{pose}}}')
        styles.append("".join(rules))
    return {"name": clip["m_Name"], "duration": seconds, "frames": frames, "unused": unused}, styles


def _layers(docs, canvas, animator, backdrop, resolve):
    parts = defaultdict(list)
    transforms = {}
    for row in docs.values():
        owner = local(row.data.get("m_GameObject"))
        if row.kind == "RectTransform":
            transforms[owner] = row
        elif row.kind == "MonoBehaviour" and int(row.data.get("m_Enabled", 1)):
            parts[owner].append(row)
    layout = CanvasLayout(parts[canvas], {})
    if min(layout.extent) <= 0:
        raise ValueError("Missing CanvasScaler in splash")
    targets, styles, body, seen = {}, [], [], set()

    def visit(rect, parent, path):
        owner = local(rect.data["m_GameObject"])
        obj = docs[owner]
        if owner in seen or path in targets or len(seen) > 128:
            raise ValueError("Ambiguous loading hierarchy")
        seen.add(owner)
        if not int(obj.data["m_IsActive"]):
            return
        geometry, spec, nested = layout.geometry(owner, rect.data, parent, parent is None)
        identity = "flow-node-" + str(int(owner))
        images = [v.data for v in parts[owner] if "m_Sprite" in v.data and "m_Color" in v.data]
        payload, tint, opacity = graphic(_one(images, "Image"), path, backdrop, resolve) if images else ("", "", 1)
        styles.append(f"#{identity}{{{geometry}{tint}opacity:{opacity:.6f};}}")
        body.append(f'<div id="{identity}">' + payload)
        if path is not None:
            targets[path] = dict(id=identity, alpha=opacity, position=spec["anchoredPosition"], scale=spec["scale"])
        for child in rect.data["m_Children"]:
            node = docs[local(child)]
            child_owner = local(node.data["m_GameObject"])
            if path is None and child_owner != animator:
                continue
            name = docs[child_owner].data["m_Name"]
            visit(node, nested, "" if path is None else (path + "/" if path else "") + name)
        body.append("</div>")

    visit(transforms[canvas], None, None)
    if backdrop not in targets or animator not in seen:
        raise ValueError("Missing animated loading tree or backdrop")
    return targets, styles, "".join(body), layout


def compile_splash(project, docs, config, resolve):
    binding = _one((o.data for o in docs.values() if o.kind == "MonoBehaviour" and config["canvas"] in o.data
                    and config["animator"] in o.data), "loading canvas controller")
    canvas, animator = (docs[local(binding[config[k]])] for k in ("canvas", "animator"))
    if canvas.kind != "Canvas" or animator.kind != "Animator":
        raise ValueError("Invalid loading canvas owner")
    script = project.resolve(binding["m_Script"])
    if script.suffix != ".cs":
        raise ValueError("Loading trigger source must be a script")
    constants = re.findall(r'\bconst\s+string\s+(\w+)\s*=\s*"(\w+)"\s*;', project.read(script).decode("utf-8-sig"))
    rules = {key: _one((v for k, v in constants if k == field), field) for key, field in config["triggers"].items()}
    if not {"loop", "finish", "reveal", "error"} <= rules.keys():
        raise ValueError("Incomplete loading states")
    controller = external(project, animator.data["m_Controller"], "AnimatorController")
    motions = motion_map(project.objects(controller.path), rules)
    targets, base, body, layout = _layers(docs, local(canvas.data["m_GameObject"]),
                                          local(animator.data["m_GameObject"]), config["background"], resolve)
    states, styles = {}, {}
    for key, ref in motions.items():
        clip = external(project, ref, "AnimationClip")
        state, styles[key] = sample(clip.data, key, targets, layout.length)
        states[key] = dict(state, trigger=rules[key], asset=project.relative(clip.path))
    return {"canvas": canvas.source_id, "animator": animator.source_id, "controller": project.relative(controller.path),
            "states": states, "nodes": len(targets)}, body, base, styles
