"""Compile optional single-page tools inside the same hidden-menu contract."""
from __future__ import annotations

import re
from unity_ui_catalog import reading_body


def bind_panels(canvas, view, ids, buttons, require):
    config = canvas.options.get("panels")
    if not config:
        return
    hide = require(config["hide"], buttons)
    groups = [require(k, ids) for k in config["groups"]]
    if not groups or hide in groups or len(groups) != len(set(groups)):
        raise ValueError("HUD visibility needs distinct targets and a visible restore button")
    view["panels"] = {"hide": hide, "groups": groups, "messages": config.get("messages", {})}
    canvas.css.extend([
        ".hud-concealed{display:none;}",
        ".unity-choice.boundary{opacity:0.4;pointer-events:none;}",
        f"#{hide}.restore{{opacity:0.38;}}#{hide}.restore:hover{{opacity:1;}}",
        ".panel-field,.panel-day,.panel-month,.panel-response{font-family:Noto Sans CJK SC;}",
        ".panel-month,.panel-response{display:block;}",
        ".panel-field{display:block;width:100%;height:2.45vw;margin-top:0.3vw;box-sizing:border-box;"
        "background-color:#282640;color:#ffffff;font-size:1.05vw;line-height:1.42vw;pointer-events:auto;"
        "border:1px #78799e;border-radius:0.45vw;padding:0.36vw;overflow:hidden;}",
        ".panel-field:focus{border-color:#91cfee;}",
        "textarea.panel-field{height:8.4vw;white-space:pre-wrap;overflow:auto;}",
        ".panel-response{height:1.6vw;line-height:1.6vw;font-size:0.92vw;color:#e2defa;margin-left:0.35vw;}",
        ".panel-day{display:inline-block;box-sizing:border-box;width:2.4vw;height:2vw;line-height:2vw;"
        "text-align:center;font-size:1vw;color:#ebeafa;}",
        ".panel-day.today{border-radius:0.85vw;background-color:#abbbf9;color:#231c39;}",
        ".panel-month{height:2vw;line-height:2vw;text-align:center;color:#e2e3ff;}",
    ])


def panel_body(canvas, spec, entry, fields):
    """Return the panel body and actions. The outer menu owns close and focus."""
    if not spec:
        return "", []
    if not canvas.options.get("panels"):
        raise ValueError("A panel needs visibility controls")
    key = entry["id"]
    kind = spec["kind"]
    panel = entry["panel"] = {"kind": kind}
    rows = []
    if kind == "reading":
        return reading_body(canvas, panel, spec["category"], key), rows
    if kind == "month":
        body = f'<div class="panel-month" id="{key}-month"></div>'
        for i, (zh, en) in enumerate(zip("日一二三四五六", ("Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"))):
            label = canvas.text.bind(f"{key}-weekday-{i}", {"zh-Hans": zh, "en": en})
            body += f'<span id="{key}-weekday-{i}" class="panel-day">{label}</span>'
        body += "".join(f'<span id="{key}-day-{day}" class="panel-day"></span>' for day in range(1, 43))
        return body, rows
    if kind not in ("memo", "list"):
        raise ValueError("Unsupported HUD panel")
    slot = spec.get("slot", "")
    if not isinstance(slot, str) or not re.fullmatch(r"[a-z0-9_-]{1,64}", slot) or slot in fields:
        raise ValueError("Expected a unique local panel save slot")
    fields.add(slot)
    panel.update(slot=slot, field=key+"-input")
    if kind == "memo":
        body = f'<textarea id="{key}-input" class="panel-field" maxlength="2048"></textarea>'
    else:
        body = f'<input id="{key}-input" type="text" maxlength="54" class="panel-field" />'
        limit = spec.get("limit", 5)
        if type(limit) is not int or not 1 <= limit <= 8:
            raise ValueError("Expected 1..8 checklist rows")
        daily = spec.get("daily", False)
        if type(daily) is not bool:
            raise ValueError("Expected a boolean daily flag")
        panel.update(limit=limit, daily=daily)
        for i in range(1, limit+1):
            rows.append({"id": key.removeprefix("unity-")+f"-row-{i}", "op": "mark",
                         "label": "", "value": i, "hidden": True})
    body += f'<div id="{key}-status" class="panel-response"></div>'
    canvas.controls.append({"source": key.removeprefix("unity-"), "name": kind, "kind": "input",
                            "id": panel["field"], "initiallyVisible": False, "menu": key})
    return body, rows
