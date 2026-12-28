"""Resolve native story inputs from a Unity direction service, camera and UI Animator."""
from __future__ import annotations

import re
from types import SimpleNamespace

import numpy as np

from unity_environment import transform_matrix
from unity_launch import _code
from unity_source import external, local


def _one(rows, role):
    found = list(rows)
    if len(found) != 1:
        raise ValueError(f"Expected one {role}, got {len(found)}")
    return found[0]


def _behaviour(docs, *fields):
    return _one((q.data for q in docs.values() if q.kind == "MonoBehaviour" and all(k in q.data for k in fields)),
                "controller with " + ", ".join(fields))


def _script(project, data):
    path = project.resolve(data["m_Script"])
    if path.suffix != ".cs" or not path.is_relative_to(project.assets) or path.stat().st_size > 1 << 20:
        raise ValueError("Expected a stage controller under Assets")
    return project.read(path).decode("utf-8-sig")


def camera_actions(source, manager, system):
    code = _code(source)
    body = _one(re.findall(r"\.ChangeHeroineAnimationImmediately\((\d+)\)", code), "camera motion")
    index = _one(re.findall(r"\.ChangeCameraTransform\((\d+)\)", code), "camera transform")
    key = _one(re.findall(r"\.Stop\(SystemSeType\.(\w+)\)", code), "camera noise")
    if ".Play" + key + "();" not in code:
        raise ValueError("Inconsistent camera audio pair")
    sound = _one((row["key"] for row in system if row["key"] == key and row.get("asset")), "camera sound")
    code = _code(manager)
    field = _one(re.findall(r"if\(DevicePlatform\.Steam\.IsPC\(\)\)\{_usedStartCameraAnimHash=(\w+);", code),
                 "desktop animation")
    state = _one(re.findall(r"int" + field + r'=Animator\.StringToHash\("(\w+)"\);', code), "camera state")
    return state, int(index), int(body), sound


def camera_path(docs, root, target):
    transforms = {local(q.data["m_GameObject"]): key for key, q in docs.items() if q.kind == "Transform"}
    path, seen = [], set()
    key = transforms[target]
    while key != transforms[root]:
        if key in seen or key not in docs or docs[key].kind != "Transform":
            raise ValueError("Camera binding must descend from the Animator")
        seen.add(key)
        row = docs[key].data
        path.append(docs[local(row["m_GameObject"])].data["m_Name"])
        key = local(row["m_Father"])
    return "node-" + transforms[target], "/".join(reversed(path))


def _translation(docs, node, target):
    transforms = {k: v for k, v in docs.items() if v.kind == "Transform"}
    parent = local(transforms[node.removeprefix("node-")].data["m_Father"])
    tree = SimpleNamespace(transforms=transforms)
    for key in (parent, target):
        seen = set()
        while key != "0":
            if key not in transforms or key in seen:
                raise ValueError("Invalid camera hierarchy")
            seen.add(key)
            key = local(transforms[key].data["m_Father"])
    local_pose = np.linalg.solve(transform_matrix(tree, parent), transform_matrix(tree, target))
    if not np.isfinite(local_pose).all():
        raise ValueError("Invalid camera address")
    return local_pose[:3, 3].tolist()


def _controller(project, animator):
    if animator.kind != "Animator":
        raise ValueError("Unbound effect Animator")
    obj = external(project, animator.data["m_Controller"], "AnimatorController")
    return project.objects(obj.path)


def _state(docs, name):
    return _one((q.data for q in docs.values() if q.kind == "AnimatorState" and q.data["m_Name"] == name
                 and float(q.data.get("m_Speed", 1)) == 1), "stage state " + name)


def sharing_states(docs, source):
    code = _code(source)

    def field(name):
        return _one(re.findall("conststring" + name + r'="(\w+)";', code), name)

    def successor(state, condition=None):
        row = _one(_state(docs, state)["m_Transitions"], "screen transition")
        edge = docs[local(row)].data
        conditions = [(int(q["m_ConditionMode"]), q["m_ConditionEvent"]) for q in edge["m_Conditions"]]
        if conditions != ([] if condition is None else [condition]) or float(edge.get("m_TransitionDuration", 0)):
            raise ValueError("Unsupported sharing transition")
        return docs[local(edge["m_DstState"])].data["m_Name"]

    start, end = field("StartAnimName"), field("EndAnimName")
    loop = successor(start)
    if successor(loop, (2, field("AnimActiveBoolName"))) != end or len({start, loop, end}) != 3:
        raise ValueError("Missing sharing exit")
    return dict(enter=start, loop=loop, leave=end)


def weight_track(clip, script):
    settings = clip["m_AnimationClipSettings"]
    seconds = float(settings["m_StopTime"])
    if not 0 < seconds <= 600 or int(settings.get("m_LoopTime", 0)):
        raise ValueError("Expected a finite volume track")
    channel = _one((c for c in clip["m_FloatCurves"] if c["attribute"] == "weight" and not c["path"]
                    and int(c["classID"]) == 114 and c["script"] == script), "animated volume weight")
    result = []
    for key in channel["curve"]["m_Curve"]:
        t, value, before, after = (float(key[f]) for f in ("time", "value", "inSlope", "outSlope"))
        if (not 0 <= t <= seconds or not 0 <= value <= 1 or int(key.get("weightedMode", 0))
                or result and t <= result[-1]["time"] or np.isnan(before) or np.isnan(after)):
            raise ValueError("Invalid volume key")
        result.append(dict(time=t, value=value, incoming=before if np.isfinite(before) else 0,
                           outgoing=after if np.isfinite(after) else 0, step=bool(np.isinf(after)),
                           holdPrevious=bool(np.isinf(before))))
    if not 2 <= len(result) <= 512:
        raise ValueError("Missing or excessive volume keys")
    return dict(duration=seconds, keys=result)


def _volume(project, docs, owner):
    # Preserve the animated pass for a host with volume support. A screen-space
    # color effect is not a substitute for an optical blur kernel.
    parts = [q for q in docs.values() if local(q.data.get("m_GameObject")) == owner]
    volume = _one((q.data for q in parts if "sharedProfile" in q.data), "opening volume")
    profile = external(project, volume["sharedProfile"], "MonoBehaviour")
    effects = [external(project, ref, "MonoBehaviour") for ref in profile.data["components"]]
    blur = _one((q for q in effects if "blurIntensity" in q.data and int(q.data["active"])), "blur pass")
    intensity = blur.data["blurIntensity"]
    if not int(intensity["m_OverrideState"]) or not 0 <= float(intensity["m_Value"]) <= 256:
        raise ValueError("Invalid blur intensity")
    controller = _controller(project, _one((q for q in parts if q.kind == "Animator"), "volume animator"))
    root = _one((q.data for q in controller.values() if q.kind == "AnimatorStateMachine"), "volume layer")
    clip = external(project, controller[local(root["m_DefaultState"])].data["m_Motion"], "AnimationClip")
    return dict(weight_track(clip.data, volume["m_Script"]), profile=project.relative(profile.path),
                effect=project.relative(blur.path), clip=project.relative(clip.path),
                blurIntensity=float(intensity["m_Value"]))


def _camera(project, docs, service, master):
    manager = _behaviour(docs, "_camTransform", "_brain", "_animator")
    intro = docs[local(service["_gameStartCameraDirection"])]
    name, index, body, sound = camera_actions(_script(project, intro.data), _script(project, manager),
                                               master["system"])
    animator = docs[local(manager["_animator"])]
    camera = docs[local(manager["_cam"])]
    if camera.kind != "Camera" or index >= len(manager["_camTransform"]):
        raise ValueError("Expected an addressable main camera")
    node, binding = camera_path(docs, local(animator.data["m_GameObject"]), local(camera.data["m_GameObject"]))
    position = _translation(docs, node, local(manager["_camTransform"][index]))
    state = _state(_controller(project, animator), name)
    clip = external(project, state["m_Motion"], "AnimationClip")
    return dict(node=node, binding=binding, clip=project.relative(clip.path)), dict(
        position=position, body=body, sound=sound, state=name,
        volume=_volume(project, docs, local(intro.data["_gameStartDirectionVolumeObject"])))


def _layers(project, docs, service, shaders):
    from unity_scenery import _material
    links = docs[local(service["_adjustAllUnstable"])].data
    paths = {}
    for ref in links.values():
        if not isinstance(ref, dict) or local(ref) != "2100000" or not ref.get("guid"):
            continue
        material = _material(project, ref)
        name = _one((k for k, shader in shaders.items() if material.get("shaderName") == shader), "screen shader")
        if name in paths:
            raise ValueError("Repeated screen material")
        paths[name] = material["asset"]
    glitch = docs[local(service["_glitch"])].data
    camera = _one((q.data for q in docs.values() if q.kind == "Camera" and
                   local(q.data["m_GameObject"]) == local(glitch["_glitchCameraObj"])), "glitch camera")
    if (set(paths) != shaders.keys() or paths.get("glitch") != project.relative(project.resolve(glitch["_glitch1Material"]))
            or (float(glitch["_cameraChangeActiveSecondsMin"]), float(glitch["_cameraChangeActiveSecondsMax"]))
            != (.3, 1.)):
        raise ValueError("Unexpected screen material set or camera cadence")
    settings = dict(fieldOfView=float(camera["field of view"]), nearPlane=float(camera["near clip plane"]),
                    farPlane=float(camera["far clip plane"]))
    return paths, settings


def screen_options(project, options, plan, reader, spec, output=None):
    if "screenEffects" in options["story"] or "stage" not in options["mixerGraph"]["channels"]:
        raise ValueError("Expected one source of screen effects and an independent audio channel")
    path = (project.root / spec["scene"]).resolve(strict=True)
    if path.suffix != ".unity" or not path.is_relative_to(project.assets):
        raise ValueError("Expected a local scene for screen effects")
    docs = project.objects(path)
    service = _behaviour(docs, "_glitch", "_adjustAllUnstable", "_gameStartCameraDirection")
    from unity_defect import defect_options
    noise, room = defect_options(project, docs, service, options["master"], output, options.get("tracks"))
    if room:
        plan["room"] = room
    layers, secondary = _layers(project, docs, service, spec["shaders"])
    camera, opening = _camera(project, docs, service, options["master"])
    # The recovered reader advances without touching the voice mixer. Keep the
    # host passband neutral and consume this command before any DSP writes.
    if "caseCommandType.VoiceDefectRatio:ReadNext();break;" not in _code(reader):
        raise ValueError("Expected a pass-through voice command")
    native = dict(materials=layers, glitchCamera=secondary, camera=camera,
                  voice=dict(pitch=1, highPassHz=0, lowPassHz=20000))
    provider = _behaviour(docs, "_screenSharing", "_screenStopRawImage", "_uiCanvas")
    animator = docs[local(provider["_screenSharing"])]
    control = _controller(project, animator)
    sharing = docs[local(service["_screenSharing"])]
    states = sharing_states(control, _script(project, sharing.data))
    if local(docs[local(provider["_uiCanvas"])].data["m_GameObject"]) != str(options["canvas"]):
        raise ValueError("Sharing must target the active HUD")
    clips = {k: external(project, _state(control, name)["m_Motion"], "AnimationClip").data for k, name in states.items()}
    plan["projection"] = dict(owner=local(animator.data["m_GameObject"]), clips=clips, opening=opening)
    return dict(options, story=dict(options["story"], screenEffects=native),
                mixerGraph=dict(options["mixerGraph"], noise=noise))

def projection_layer(canvas, writer, spec):
    """Sample the Unity overlay below the speech controls and outside their input path."""
    from unity_directions import screen_box, _style
    from unity_splash import sample
    owners = {local(q.data["m_GameObject"]): key for key, q in canvas.transforms.items() if q.kind == "RectTransform"}
    docs = canvas.documents
    identity = writer.element("projection")
    body = [f'<div id="{identity}" class="stage-layer" style="display:none">']
    layers, targets, seen = {}, {}, set()
    for q in docs.values():
        if q.kind == "MonoBehaviour" and "m_Sprite" in q.data and int(q.data.get("m_Enabled", 1)):
            layers.setdefault(local(q.data["m_GameObject"]), []).append(q.data)

    def visit(key, path):
        if key in seen or len(seen) >= 128:
            raise ValueError("Invalid sharing tree")
        seen.add(key)
        rect = canvas.transforms[key].data
        obj = local(rect["m_GameObject"])
        if obj in layers:
            image = _one(layers[obj], "sharing image")
            if path in targets:
                raise ValueError("Duplicate sharing binding")
            box = screen_box(canvas.layout, canvas.transforms, key)
            element = writer.element("projection-" + obj)
            style = _style(canvas, box)
            item = dict(id=element, source=obj, kind="image", canvasGroupAlpha=1.)
            opaque = dict(image, m_Color=dict(image["m_Color"], a=1))
            _, image_html = canvas.graphic(item, opaque, [1, 1], box[2:])
            if not image_html:
                raise ValueError("Missing projection image " + path)
            body.append(f'<div id="{element}" class="stage-item" style="{style}">{image_html}</div>')
            geom = canvas.layout.rect(obj, rect)
            targets[path] = dict(id=element, position=geom["anchoredPosition"], scale=geom["scale"],
                                 alpha=float(image["m_Color"]["a"]))
        for link in rect["m_Children"]:
            child = local(link)
            go = local(canvas.transforms[child].data["m_GameObject"])
            name = docs[go].data["m_Name"]
            visit(child, (path + "/" if path else "") + name)

    visit(owners[spec["owner"]], "")
    stages = {}
    for stage, clip in spec["clips"].items():
        cue, styles = sample(clip, stage, targets, canvas.layout.length, root=identity)
        if cue["unused"]:
            raise ValueError("Unbound projection channels")
        canvas.css.extend(styles)
        stages[stage] = cue
    body.append("</div>")
    return dict(id=identity, phases=stages, opening=spec["opening"]), "".join(body)
