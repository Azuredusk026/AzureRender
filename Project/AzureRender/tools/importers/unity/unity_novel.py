"""Compile chapter shelves, cue pools and dialogue controls alongside the Canvas."""
from __future__ import annotations

from collections import defaultdict
from itertools import groupby

from unity_ui_text import translated
from unity_widgets import MenuWriter


def sound_cues(chapters, sounds):
    desired = {r["args"][0] for c in chapters for r in c["rows"] if r["op"] == "PlaySE"}
    assets = defaultdict(set)
    for record in sounds.values():
        if record.get("name") in desired:
            assets[record["name"]].add(record["asset"])
    if set(assets) != desired or any(len(v) != 1 for v in assets.values()):
        raise ValueError("Unbound or ambiguous presentation sound")
    return {name: next(iter(assets[name])) for name in sorted(assets)}


def performance(master, spec):
    """One-based program references. Keep the original master order, including unlock dependencies."""
    for name, message in spec.get("messages", {}).items():
        if isinstance(message, str) and message not in master["text"] and not message.startswith("ui_"):
            continue
        text = master["text"].get(message) if isinstance(message, str) else message
        if not isinstance(text, dict) or not all(translated(text, k).strip() for k in master.get("languages") or ["en"]):
            raise ValueError("Missing localized story message " + name)
    active, excluded, maximum = [], [], 0
    for i, chapter in enumerate(master["chapters"], 1):
        commands = chapter["rows"]
        spoken = [r for r in commands if r["op"] in ("Text", "VoiceText", "PomodoroVoiceText", "AddTextLoop")
                  and r.get("text") in master["text"]]
        if not spoken:
            excluded.append(chapter["id"])
            continue
        active.append((i, chapter["type"]))
        for op, batch in groupby(commands, lambda row: row["op"]):
            if op in ("Selection", "TutorialSelection"):
                options = list(batch)
                if any(o.get("text") not in master["text"] for o in options) or len(options) > 8:
                    raise ValueError("Missing or excessive dialogue choices in " + chapter["id"])
                maximum = max(maximum, len(options))

    def members(names, label):
        known = set()
        for value in names:
            chosen = {i for i, kind in active if kind == value or value.endswith("*") and kind.startswith(value[:-1])}
            if not chosen:
                raise ValueError("No available chapter for " + label + " " + value)
            known.update(chosen)
        return sorted(known)

    shelves = {}
    for key, rule in spec["shelves"].items():
        if isinstance(rule["title"], str) and rule["title"] not in master["text"]:
            raise ValueError("Unknown shelf title " + rule["title"])
        if rule.get("selectSeries"):
            groups = master["episodes"]["series"]
            if not groups:
                raise ValueError("No collaboration series for " + key)
            shelves[key] = {"title": rule["title"], "selectSeries": True,
                            "chapters": [series["chapters"][0] for series in groups]}
            continue
        refs = members(rule["include"], "shelf")
        if not refs:
            raise ValueError("No playable chapters in " + key)
        shelves[key] = {"title": rule["title"], "chapters": refs}
    pools = {key: members(names, "signal") for key, names in spec.get("signals", {}).items()}
    windows = {item["key"] for item in master.get("environments", ())
               if item.get("window") is not None and item["access"]["kind"] == "purchase"}
    unlocks = {}
    for index in pools.get("scenery", ()):
        chapter = master["chapters"][index-1]
        args = chapter.get("args")
        if chapter.get("content") != "PurchaseEnvironment" or not args or args[0] not in windows:
            raise ValueError("Unbound purchasable window for " + chapter["id"])
        unlocks.setdefault(args[0], []).append(index)
    return {"shelves": shelves, "order": list(shelves), "signals": pools, "excluded": excluded,
            "windowStories": unlocks,
            "choices": maximum, "messages": spec["messages"], "rows": 7,
            "conditionItems": spec.get("conditionItems", {}), "projections": spec.get("projections", {})}

def novel_menu(writer, view, title, category):
    data = view["novel"]
    if category not in data["shelves"]:
        raise ValueError("Unknown conversation shelf")
    writer.entry.update(form="novel", shelf=category)
    markup = [writer.begin("unity-form archive", title), '<div class="archive-tabs">']
    for i, key in enumerate(data["order"], 1):
        markup.append(writer.button("shelf-" + str(i), data["shelves"][key]["title"],
                                    "form-tab", "shelf", key))
    markup.append('</div><div class="archive-rows">')
    for n in range(1, data["rows"] + 1):
        markup.append(writer.button("episode-" + str(n), "", "form-button entry", "episode", n))
    markup.extend(['</div><div class="archive-controls">',
                   writer.button("back", "‹", "form-key", "page", -1),
                   writer.label("page", "", "archive-total", "span"),
                   writer.button("next", "›", "form-key", "page", 1), "</div>",
                   writer.label("prompt", "", "form-foot"), "</div>"])
    return "".join(markup)


def dialogue(canvas, ids, view):
    data = view["novel"]
    msg = data["messages"]
    if not 0 < len(data["order"]) <= 8:
        raise ValueError("Expected one to eight shelves")
    width = 46 / min(4, len(data["order"])) - .4
    canvas.css.extend([
        ".unity-form.archive{left:2.1vw;top:.8vw;width:49.6vw;height:43.1vw;"
        "border-radius:.9vw;background-color:#0c0d21db;}",
        ".archive-tabs,.archive-controls{text-align:center;display:block;height:3.05vw;}",
        ".archive-tabs{height:6.55vw;margin-left:1.8vw;width:46vw;white-space:normal;}",
        f".archive-tabs .form-tab{{width:{width:.3f}vw;margin:0 .16vw .32vw .16vw;}}",
        ".archive-rows{display:block;height:26.7vw;margin-left:1.9vw;}",
        ".archive .entry{display:block;width:45.8vw;height:3.32vw;line-height:3.12vw;margin-bottom:.43vw;"
        "padding:0 1vw;font-size:1.24vw;text-align:left;background-color:#444562a3;border-color:#79799e73;}",
        ".archive .entry.locked{color:#b9b6c9;background-color:#121324bf;}",
        ".archive .entry.read{color:#e3d5fc;}",
        ".archive .entry.selected{color:#fff6ce;background-color:#4c4163ec;}",
        ".archive .entry:hover{background-color:#545577df;}",
        ".archive-total{display:inline-block;line-height:2.4vw;vertical-align:top;width:10vw;font-size:1.15vw;}",
        ".archive .form-foot{width:45.6vw;bottom:.47vw;}",
        ".dialogue,.voice-line{position:absolute;font-family:Noto Sans CJK SC;color:#ffffff;z-index:22;}",
        ".dialogue{left:0;top:0;width:100%;height:100%;pointer-events:auto;background-color:transparent;}",
        ".speech,.replies,.voice-line{background-color:#121429dc;border-radius:.95vw;}",
        ".speech{position:absolute;bottom:2.3vw;left:12.5vw;width:75vw;height:12vw;}",
        ".speech-title{position:absolute;left:2vw;top:.75vw;font-size:1.1vw;color:#e5c9ff;line-height:1.8vw;"
        "width:43vw;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;}",
        ".speech-body,.voice-line,.dialogue .reply{white-space:pre-wrap;word-break:break-word;}",
        ".speech-body{position:absolute;top:3vw;left:2vw;width:58.6vw;height:8vw;overflow:auto;"
        "font-size:1.46vw;line-height:1.97vw;}",
        ".speech-tools{position:absolute;top:.66vw;right:1vw;}",
        ".speech-tools .form-button{width:7vw;margin-left:.35vw;}",
        ".dialogue .proceed{position:absolute;right:1.45vw;bottom:1.3vw;width:10.8vw;height:3.2vw;"
        "line-height:2.96vw;font-size:1.24vw;color:#ffffff;background-color:#594979ce;}",
        ".dialogue .proceed:hover{background-color:#83629e;}",
        ".replies{position:absolute;right:3vw;bottom:15.2vw;width:30.6vw;padding:.8vw .8vw .4vw;}",
        ".dialogue .reply{display:block;width:30.6vw;min-height:3vw;height:auto;line-height:1.6vw;"
        "padding:.6vw;margin-bottom:.42vw;font-size:1.17vw;}",
        ".dialogue .reply.used{opacity:.5;pointer-events:none;}",
        ".voice-line{pointer-events:none;left:28vw;bottom:11.8vw;width:42vw;padding:.82vw 1vw;"
        "text-align:center;line-height:1.6vw;font-size:1.23vw;}",
    ])
    entry = {"id": "unity-dialogue", "items": []}
    w = MenuWriter(canvas, ids, entry)
    data["stage"] = entry
    markup = ['<div id="unity-dialogue" class="dialogue" style="display:none">',
              '<div id="unity-dialogue-card" class="speech">', w.label("title", "", "speech-title"),
              w.label("text", "", "speech-body"), '<div class="speech-tools">']
    for name in ("auto", "replay", "back"):
        markup.append(w.button(name, msg[name], "form-button", name, True))
    markup.extend(["</div>", w.button("next", msg["next"], "form-button proceed", "next", True),
                   '</div><div id="unity-dialogue-replies" class="replies" style="display:none">'])
    for n in range(1, data["choices"] + 1):
        markup.append(w.button("choice-" + str(n), "", "form-button reply", "choice", n))
    markup.append('</div>')
    if getattr(canvas, "options", {}).get("directions"):
        from unity_directions import stage_layers
        plan = canvas.options["directions"]
        data["directions"], layers = stage_layers(canvas, w, plan)
        if plan.get("room"):
            data["directions"]["room"] = plan["room"]
        if plan.get("projection"):
            from unity_stage_media import projection_layer
            data["directions"]["projection"], images = projection_layer(canvas, w, plan["projection"])
            markup.insert(1, images)
        markup.append(layers)
    markup.append('</div><div id="unity-voice-line" class="voice-line" style="display:none"></div>')
    return "".join(markup)
