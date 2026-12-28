"""Compile timed visual commands from serialized UI components and source call sites."""
from __future__ import annotations

import math
import re

from unity_credits import credits
from unity_launch import _code
from unity_source import local


_NUMBER = r"(\d+(?:\.\d+)?)f?"


def _unique(rows, label):
    found = list(rows)
    if len(found) != 1:
        raise ValueError(f"Expected one {label}, found {len(found)}")
    return found[0]


def _time(value):
    number = float(value)
    if not 0 < number <= 60:
        raise ValueError("Invalid focus duration")
    return number


def focus_timings(reader, motion):
    """Read shared switch cases, the linear turn and the ping-pong scale."""
    source = _code(motion).partition("Activate(FocusTypefocusType){")[2].split("voidActivate()", 1)[0]

    def value(pattern):
        return _time(_unique(re.findall(pattern, source), "focus tween"))

    angle = _unique(re.findall(r"DOLocalRotate\(newVector3\(0f?,0f?,(-?\d+(?:\.\d+)?)f?\),duration,", source),
                    "focus rotation")
    common = dict(angle=-float(angle), pulse=value(r"floatduration2=" + _NUMBER + ";"),
                  peak=value(r"endValue=_localScale\*" + _NUMBER + ";"))
    if (not 0 < abs(common["angle"]) <= 3600 or common["peak"] > 4
            or "DOScale(endValue,duration2).SetLoops(-1,LoopType.Yoyo)" not in source):
        raise ValueError("Unsupported focus tween")
    result = {}
    for labels, turn in re.findall(r"((?:caseFocusType\.\w+:)+)duration=" + _NUMBER + ";break;", source):
        for name in re.findall(r"caseFocusType\.(\w+):", labels):
            op = "TutorialFocus" + name
            if op in result:
                raise ValueError("Duplicate focus case")
            result[op] = dict(common, turn=_time(turn))
    cases = re.split(r"caseCommandType\.", _code(reader))
    for op, item in result.items():
        body = _unique((s for s in cases if s.startswith(op + ":")), op)
        key = op.removeprefix("Tutorial")
        item["seconds"] = _time(_unique(re.findall(r"_tutorialService\." + key + r"\(" + _NUMBER + r"\)", body), op))
    if not result:
        raise ValueError("Expected focus commands")
    return result


def direction_options(project, options, audio=None, output=None):
    paths = options.get("story", {}).get("directions")
    if not paths:
        return options

    def read(field):
        path = (project.root / paths[field]).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets) or path.stat().st_size > 1024**2:
            raise ValueError("Expected a Unity presentation source under Assets")
        return project.read(path).decode("utf-8-sig")

    reader = read("reader")
    cues = focus_timings(reader, read("focus"))
    if options.get("mixerGraph") and audio is not None:
        from unity_score import score_plan
        graph = options["mixerGraph"]
        stage = score_plan(reader, options["master"], audio, options.get("tracks", []), graph["channels"].get("scenery"))
        options = dict(options, mixerGraph=dict(graph, score=stage))
    enabled = {row["op"] for chapter in options["master"]["chapters"] for row in chapter["rows"]}
    missing = {op for op in enabled if op.startswith("TutorialFocus")} - cues.keys()
    if missing:
        raise ValueError("Unbound focus command: " + ", ".join(sorted(missing)))
    plan = {"focus": {k: v for k, v in cues.items() if k in enabled}, "prompt": "ReadNextForScript" in enabled,
            "credits": "StartEndCredits" in enabled}
    if paths.get("screen"):
        from unity_stage_media import screen_options
        options = screen_options(project, options, plan, reader, paths["screen"], output)
    return dict(options, directions=plan)


def screen_box(layout, transforms, key):
    """Project scaled anchors through the same arranged parent chain as the live HUD."""
    chain, seen = [], set()
    while True:
        if key in seen or key not in transforms:
            raise ValueError("Missing Canvas ancestor or transform cycle")
        seen.add(key)
        transform = transforms[key].data
        owner = local(transform["m_GameObject"])
        if owner == str(layout.config["canvas"]):
            break
        chain.append(layout.rect(owner, transform))
        key = local(transform.get("m_Father"))
    pos, size, scale = [0., 0.], list(layout.extent), [1., 1.]
    for rect in reversed(chain):
        for i in range(2):
            low, high, pivot, offset = (rect[k][i] for k in ("anchorMin", "anchorMax", "pivot", "anchoredPosition"))
            if i:
                low, high, pivot, offset = 1-high, 1-low, 1-pivot, -offset
            span = ((high-low)*size[i] + rect["sizeDelta"][i]*scale[i])*abs(rect["scale"][i])
            pos[i] += size[i]*(low+(high-low)*pivot) + offset*scale[i] - span*pivot
            size[i] = span
            scale[i] *= abs(rect["scale"][i])
    if min(size) <= 0 or not all(math.isfinite(v) for v in (*pos, *size)):
        raise ValueError("Invalid focus geometry")
    return (*pos, *size)


def _style(canvas, box):
    return "position:absolute;" + "".join(k + ":" + canvas.layout.length(x) + ";"
                                          for k, x in zip(("left", "top", "width", "height"), box))


def _source(docs, name):
    return _unique((row.data for row in docs.values() if row.kind == "MonoBehaviour" and name in row.data), name)


def stage_layers(canvas, writer, plan):
    docs = canvas.documents
    owner_keys = {local(tr.data["m_GameObject"]): k for k, tr in canvas.transforms.items()}
    markup = []
    cue = {"focus": {}, "opacitySteps": 32}
    canvas.css.extend([
        ".stage-layer{position:absolute;left:0;top:0;width:100%;height:100%;pointer-events:none;}",
        ".stage-item{position:absolute;pointer-events:none;}",
        ".dialogue.actor-input{pointer-events:none;}",
        ".dialogue .stage-skip{position:absolute;bottom:1.6vw;right:2vw;width:7vw;}",
        ".stage-fade{background-color:#000000;}",
    ])
    for i in range(cue["opacitySteps"] + 1):
        canvas.css.append(f'.stage-alpha-{i}{{opacity:{i / cue["opacitySteps"]:.6f};}}')

    def graphic(identity, data, size, **extra):
        image = dict(id=identity, source=local(data["m_GameObject"]), kind="image", canvasGroupAlpha=1., **extra)
        _, html = canvas.graphic(image, data, [1, 1], size)
        if not html:
            raise ValueError("Missing stage Sprite " + identity)
        return html

    def box(data):
        return screen_box(canvas.layout, canvas.transforms, owner_keys[local(data["m_GameObject"])])

    for op, timing in sorted(plan["focus"].items()):
        name = op.removeprefix("TutorialFocus")
        field = "_" + name[0].lower() + name[1:] + "FocusUI"
        source = docs[local(_source(docs, field)[field])].data
        pointer = docs[local(source["_focusImage"])].data
        mask = docs[local(source["_maskImage"])].data
        left, top, width, height = box(pointer)
        target = (round(left+width/2), round(top+height/2))
        root = writer.element("spot-" + name)
        ring = root + "-pointer"
        markup.extend([f'<div id="{root}" class="stage-layer" style="display:none">',
                       graphic(root, mask, canvas.layout.extent, focusCenter=target),
                       f'<div id="{ring}" class="stage-item" style="{_style(canvas, (left,top,width,height))}">',
                       graphic(ring, pointer, [width, height]), '</div></div>'])
        frames = math.ceil(timing["seconds"] * 30)
        cue["focus"][op] = dict(id=root, duration=timing["seconds"], frames=frames, center=target)
        for i in range(frames):
            t = i * timing["seconds"] / frames
            angle = timing["angle"] * (t % timing["turn"]) / timing["turn"]
            scale = 1 + (timing["peak"]-1)*(1-abs(t/timing["pulse"] % 2-1))
            canvas.css.append(f"#{ring}.pose-{i}{{transform:rotate({angle:.4f}deg) scale({scale:.5f},{scale:.5f});}}")
    if plan["prompt"]:
        prompt = _source(docs, "_wantTalkNormalSprite")
        data = dict(docs[local(prompt["_wantTalkImage"])].data, m_Sprite=prompt["_wantTalkNormalSprite"])
        area = box(data)
        attributes = f' style="display:none;{_style(canvas, area)}"'
        button = writer.button("prompt", "", "unity-button", "approach", True, attributes)
        key = cue["prompt"] = writer.entry["items"][-1]["id"]
        markup.append(button.replace("</button>", graphic(key, data, area[2:]) + "</button>"))
    if plan["credits"]:
        cue["fade"] = writer.element("fade")
        markup.append(f'<div id="{cue["fade"]}" class="stage-layer stage-fade" style="display:none"></div>')
        fields = _source(docs, "_creditsCanvasGroups")
        cue["credits"], pages = credits(canvas, owner_keys, fields, writer, graphic)
        markup.append(pages)
    markup.append(writer.button("skip", canvas.options["story"]["messages"]["skip"], "form-button stage-skip",
                                "skip", True, ' style="display:none"'))
    return cue, "".join(markup)
