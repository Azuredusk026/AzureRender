"""Compile typed form bindings against declared, source-owned save members."""
from __future__ import annotations

from unity_source import component

_WINDOW = "azure.window-presentation"
_SAMPLING = "azure.scene-sampling"
_LANGUAGES = {"ja": "日本語", "en": "English", "zh-Hans": "简体中文", "zh-Hant": "繁體中文",
              "pt-BR": "Português", "ko": "한국어", "ru": "Русский"}


def _range(initial, lo, hi, step, **values):
    return dict(initial=initial, lo=lo, hi=hi, step=step, **values)


def _options(initial, choices, **values):
    return dict(initial=initial, choices=list(choices), **values)


def form_fields(tabs, declarations, languages, locale):
    if locale not in languages or any(code not in _LANGUAGES for code in languages):
        raise ValueError("Unknown preferences locale")
    declared = {r["name"]: r["type"] for r in declarations}
    kinds = {
        "language": _options(locale, languages, labels=[_LANGUAGES[k] for k in languages], change="locale"),
        "clock": _options(0, [0, 1], labels=["24 h", "12 h"], change="clock"),
        "weekday": _options(0, range(7)),
        "top": _options(False, [False, True], target=_WINDOW, field="alwaysOnTop", pending=True),
        "sleep": _options(1, [0, 1], target=_WINDOW, field="screenSleepMode"),
        "mode": _options(0, [0, 1], target=_WINDOW, field="mode", pending=True),
        "size": _options(0, range(4), target=_WINDOW, field="resolution", pending=True),
        "quality": _options(-1, range(-1, 3), slot="render-quality"),
        "scale": _range(100, 35, 100, 5, suffix="%", target=_SAMPLING, field="scalePercent"),
        "foreground": _range(60, 10, 250, 5, target=_WINDOW, field="activeFrameRate"),
        "background": _range(24, 10, 250, 1, target=_WINDOW, field="inactiveFrameRate"),
        "vsync": _options(False, [False, True], target=_WINDOW, field="vsync"),
        "toggle": _options(True, [False, True]),
        "seconds": _range(15, 5, 600, 5, suffix=" s"),
        "chime": _options(1, range(4), labels=["–", "A", "B", "C"], change="chime")
    }
    for role in ("selfTalk", "timerEnabled", "timerNotify", "reminderNotify"):
        kinds[role] = _options(True, [False, True])
    for bus in ("master", "music", "system", "voice", "ambient", "interaction", "timer"):
        kinds[bus] = _range(50, 0, 100, 5, suffix="%", change="volume", bus=bus)
    fields, ids, pages = [], set(), set()
    for page, _, entries in tabs:
        if page in pages or not 1 <= len(entries) <= 8:
            raise ValueError("Duplicate or oversized preference page")
        pages.add(page)
        for key, title, role in entries:
            if key in ids:
                raise ValueError("Duplicate preference " + key)
            if key not in declared or role not in kinds:
                raise ValueError("Unknown preference binding " + key)
            info = kinds[role]
            if ((declared[key] == "bool") != (type(info["initial"]) is bool)
                    or (role in ("foreground", "background", "scale") and declared[key] != "int")
                    or ("bus" in info and declared[key] != "VolumeInfo")):
                raise ValueError("Unexpected source preference type for " + key)
            ids.add(key)
            fields.append(dict(info, id=key, role=role, title=title, page=page))
    return fields


def mount_preferences(node, fields):
    """The primary input owner is also the single owner of presentation requests."""
    components = node["components"]
    for kind in (_WINDOW, _SAMPLING):
        selected = {f["field"]: f["initial"] for f in fields if f.get("target") == kind}
        if not selected:
            continue
        if kind in components:
            if any(key not in components[kind]["data"] for key in selected):
                raise ValueError("Conflicting preference component: " + kind)
            continue
        components[kind] = component(kind, selected)


def assemble_preferences(canvas, view, ids, require):
    import re
    config = canvas.options.get("account")
    if not config:
        return
    if "masterCatalog" not in canvas.options or not re.fullmatch(r"[a-z0-9_-]{1,64}", config["slot"]):
        raise ValueError("Expected account storage and a Master catalog")
    view["account"] = {"slot": config["slot"], "level": require(config["level"], ids)}
    if "catalogAccess" in config:
        mode = config["catalogAccess"]
        if mode not in ("progression", "all"):
            raise ValueError("Expected a supported catalog access policy")
        view["account"]["catalogAccess"] = mode
    settings = canvas.options.get("preferences")
    if not settings:
        return
    master = canvas.options["master"]
    tabs = settings["tabs"]
    if not 1 <= len(tabs) <= 8:
        raise ValueError("Expected one to eight preference tabs")
    rows = form_fields(tabs, master["settings"], master["languages"], canvas.text.locale)
    for field in rows:
        keys = settings.get("options", {}).get(field["role"])
        if keys is None and field.get("choices") == [False, True]:
            keys = settings.get("boolean")
        if keys is not None:
            if len(keys) != len(field["choices"]):
                raise ValueError("Incorrect choice count for " + field["id"])
            if any(k.startswith("ui_") and k not in canvas.text.table for k in keys):
                raise ValueError("Missing option string for " + field["id"])
            field["labels"] = keys
    view["preferences"] = {"pages": [p[0] for p in tabs], "fields": rows,
                           "hints": settings.get("hints", {})}


def preference_menu(w, view, title):
    if "preferences" not in view or "menu" in view["preferences"]:
        raise ValueError("Expected one preferences form")
    config = view["preferences"]
    config["menu"] = w.key
    w.entry["form"] = "preferences"
    pages = w.canvas.options["preferences"]["tabs"]
    w.canvas.css.extend([
        ".settings-tabs{width:62.8vw;text-align:center;border-bottom:1px #8188a6a0;}",
        ".settings-tabs .form-tab{margin:0 0.16vw;width:" + str(round(61 / len(pages), 3)) + "vw;}",
        ".settings-page{display:block;width:51vw;margin-left:5.9vw;margin-top:0.45vw;}",
        ".settings-heading{height:3vw;line-height:3vw;padding-left:0.75vw;margin-bottom:0.4vw;"
        "background-color:#45425f66;font-size:1.6vw;}",
        ".settings-row{display:block;height:3.48vw;width:100%;box-sizing:border-box;}",
        ".settings-label,.settings-value{display:inline-block;box-sizing:border-box;"
        "height:2.35vw;line-height:2.28vw;text-align:center;font-size:1.15vw;"
        "white-space:nowrap;text-overflow:ellipsis;overflow:hidden;vertical-align:top;}",
        ".settings-label{width:25.9vw;text-align:left;padding-left:1.2vw;}",
        ".settings-value{width:17.8vw;margin:0 0.25vw;border:1px #8787a896;"
        "line-height:2.15vw;background-color:#17162ad4;border-radius:0.35vw;}",
        ".settings-page .form-button{width:17.8vw;margin:0 0.25vw;}",
    ])
    out = [w.begin("unity-form settings", title), '<div class="settings-tabs">']
    for page, caption, _ in pages:
        out.append(w.button("tab-"+page, caption, "form-tab", "tab", page))
    out.append("</div>")
    for page, caption, _ in pages:
        out += [f'<div id="{w.element(page)}" class="settings-page" style="display:none">',
                w.label("heading-"+page, caption, "settings-heading")]
        for row in config["fields"]:
            if row["page"] != page:
                continue
            name = row["id"]
            out += ['<div class="settings-row">', w.label(name+"-title", row["title"], "settings-label"),
                    w.button(name+"-prev", "‹", "form-key", "adjust", [name, -1]),
                    w.button(name+"-value", "", "form-button", "adjust", [name, 1]),
                    w.button(name+"-next", "›", "form-key", "adjust", [name, 1]), "</div>"]
        out.append("</div>")
    out += [w.label("hint", "", "form-foot"), "</div>"]
    return "".join(out)
