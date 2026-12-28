"""Sample a looping Unity Image sequence without baking one texture per frame."""
from __future__ import annotations

import re

from unity_launch import _code
from unity_source import external, local


def guide_options(project, options):
    rule = options.get("director", {}).get("invitation", {})
    if not rule.get("animator"):
        return options
    from unity_stage_media import _behaviour, _controller, _script
    scene = (project.root / rule["scene"]).resolve(strict=True)
    if scene.suffix != ".unity" or not scene.is_relative_to(project.assets):
        raise ValueError("Expected an invitation Canvas under Assets")
    docs = project.objects(scene)
    field, image = rule["animator"], rule["guide"]
    guide = _behaviour(docs, field, *image.values())
    animator = docs[local(guide[field])]
    if local(guide["m_GameObject"]) != local(animator.data["m_GameObject"]):
        raise ValueError("Invitation Animator must own the guide")
    graph = _controller(project, animator)
    tree, = [q.data for q in graph.values() if q.kind == "AnimatorStateMachine"]
    code = _code(_script(project, guide))
    # Match the two arms in both methods. Their conditions must agree on which
    # sprite and which animation trigger belong to the same collaboration mode.
    sprite = image["image"] + r"\.sprite=(\w+);"
    trigger = field + r'\.SetTrigger\("(\w+)"\);'

    def branches(body):
        rows = re.findall(r"if\(([\w.]+==[\w.]+)\)\{"+body+r"\}else\{"+body+r"\}", code)
        if len(rows) != 1:
            raise ValueError("Unrecognized guide sprite or trigger switch")
        return rows[0]

    test, first, second = branches(sprite)
    condition, normal, special = branches(trigger)
    if condition != test or (first, second) != (image["normal"], image["special"]) or normal == special:
        raise ValueError("Inconsistent invitation branches")
    clips = {}
    for name, event in (("normal", normal), ("special", special)):
        edges = [graph[local(q)].data for q in tree["m_AnyStateTransitions"]]
        edge, = [q for q in edges if [(int(t["m_ConditionMode"]), t["m_ConditionEvent"])
                                      for t in q["m_Conditions"]] == [(1, event)]]
        state = graph[local(edge["m_DstState"])]
        if (state.kind != "AnimatorState" or float(state.data["m_Speed"]) != 1
                or int(edge["m_HasExitTime"]) or float(edge["m_TransitionOffset"]) or int(edge["m_Mute"])):
            raise ValueError("Unexpected invitation sequence timing")
        clips[name] = external(project, state.data["m_Motion"], "AnimationClip").data
    delay, = re.findall(r"\.DOFade\(1f,([0-9.]+)f\)\.OnComplete\(", code)
    offset, = re.findall(r"\.anchoredPosition\.y\+(-?[0-9.]+)f;", code)
    if not 0 < float(delay) <= 5 or not -1024 <= float(offset) <= 1024:
        raise ValueError("Invalid invitation entrance")
    return dict(options, guideAnimation=dict(clips=clips, delay=float(delay), offset=float(offset)))


def sequence(canvas, name, root, icon, clip):
    from unity_splash import sample
    refs, = clip["m_PPtrCurves"]
    timing = clip["m_AnimationClipSettings"]
    if (int(refs["classID"]) != 114 or refs["path"] != icon["name"]
            or float(timing.get("m_StartTime", 0)) != 0 or int(timing["m_LoopTime"]) != 1):
        raise ValueError("Expected a looping Image on the animated path")
    target = dict(id=icon["id"], position=icon["anchoredPosition"], scale=icon["scale"], alpha=icon["alpha"])
    pose, styles = sample(dict(clip, m_PPtrCurves=[]), name, {refs["path"]: target}, canvas.layout.length, root=root)
    if pose["unused"]:
        raise ValueError("Unbound invitation poses")
    rate = float(clip["m_SampleRate"])
    images, previous = {}, -1
    for row in refs["curve"]:
        t = float(row["time"])
        if not previous < t <= pose["duration"] or t < 0 or abs(t*rate-round(t*rate)) > .001:
            raise ValueError("Unordered or off-grid sprite key")
        path = canvas.resolver(row["value"])
        if not path or round(t*rate) in images:
            raise ValueError("Unbound or ambiguous sprite key")
        images[round(t*rate)] = "assets:/"+path
        previous = t
    if 0 not in images:
        raise ValueError("Missing first sprite key")
    steps, seen = [], {}
    for frame, rule in enumerate(styles[:-1]):
        css = rule[rule.index("{"):]
        if css not in seen:
            seen[css] = name+"-"+str(frame)
            canvas.css.append(rule)
        sprite = images.get(frame, steps[-1][2] if steps else None)
        if not steps or steps[-1][1:] != [seen[css], sprite]:
            steps.append([frame, seen[css], sprite])
    return dict(steps=steps, duration=pose["duration"], rate=rate, frames=pose["frames"])


def animate(canvas, guide, icon, plan):
    guide["loops"] = {key: sequence(canvas, key, guide["id"], icon, clip) for key, clip in plan["clips"].items()}
    for key, loop in guide["loops"].items():
        if loop["steps"][-1][2] != guide[key]:
            raise ValueError("The loop does not return to its resting sprite")
    guide["delay"] = plan["delay"]
    count = guide["fadeFrames"] = max(1, round(plan["delay"] * max(v["rate"] for v in guide["loops"].values())))
    for frame in range(count+1):
        mix = frame/count
        dy = canvas.layout.length(-plan["offset"]*(1-mix))
        canvas.css.append(f'#{guide["id"]}.show-{frame}{{opacity:{mix:.6g};transform:translateY({dy});}}')
