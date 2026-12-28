"""Bind authored idle and running timer panels to fixed-step controls."""
from __future__ import annotations

from unity_music import mount_source, publish_clip
from unity_timer_presets import bind_storage, timer_contract


def timer_options(project, master, output, options):
    """Pair start and end cues by their stable master table codes."""
    timers = options.get("timers") or {}
    if "persistence" in timers:
        options = dict(options, timerStorage=timer_contract(project, timers))
    config = timers.get("sounds")
    if not config:
        return options
    groups = [obj["data"][config["collection"]] for asset in master if asset["name"] == config["master"]
              for obj in asset["objects"] if config["collection"] in obj["data"]]
    if len(groups) != 1:
        raise ValueError("Expected one timer sound catalog")
    entries = {str(row["SeSound"]): row["AudioClip"] for row in groups[0]}
    if not entries or len(entries) != len(groups[0]):
        raise ValueError("Missing or duplicate timer cue")

    def cue(code):
        if str(code) not in entries:
            raise ValueError("Unbound timer sound")
        return publish_clip(project, output, entries[str(code)], "chime")["asset"]

    pairs = [{"start": cue(row["start"]), "finish": cue(row["finish"])} for row in config["pairs"]]
    if not pairs:
        raise ValueError("Missing timer start and end pairs")
    return dict(options, chimes={"pairs": pairs, "pause": cue(config["pause"]), "node": "unity-chime"})


def mount_chimes(nodes, options):
    sounds = (options or {}).get("chimes")
    if sounds:
        mount_source(nodes, sounds["node"], "Timer", "unityTimerCue", sounds["pairs"][0]["start"],
                     options["timers"]["sounds"].get("volume", .32))


def read_setting(canvas, row):
    """Keep authored default numbers. Validate range before exposing any input."""
    values = [part.data.get("m_text", part.data.get("m_Text")) for part in canvas.parts(row["text"])
              if "m_text" in part.data or "m_Text" in part.data]
    if len(values) != 1:
        raise ValueError("Expected one numeric timer label")
    value = int(str(values[0]).rstrip("\u200b").strip())
    if not 1 <= row["min"] <= value <= row["max"] <= 999:
        raise ValueError("Invalid timer setting range")
    return dict(row, value=value)


def bind_timers(canvas, view, ids, buttons, require):
    config = canvas.options.get("timers")
    if not config:
        return
    result = {}
    for mode in ("interval", "elapsed"):
        src = config[mode]
        timer = {k: require(src[k], ids) for k in ("controller", "idle", "run", "time", "phase", "shade")}
        for key in ("start", "pause", "reset", "skip", "edit"):
            if key in src:
                timer[key] = require(src[key], buttons)
        for key in ("counter", "rest", "base"):
            if key in src:
                timer[key] = require(src[key], ids)
        parts = canvas.parts(src["controller"])
        for state in ("play", "pause"):
            field = "_" + state + "ButtonSprite"
            matches = [p.data[field] for p in parts if field in p.data]
            icon = canvas.resolver(matches[0]) if len(matches) == 1 else None
            if not icon:
                raise ValueError("Missing timer icon " + field)
            timer[state + "Icon"] = "assets:/" + icon
        if mode == "interval":
            timer["summary"] = "summary-" + src["idle"]
            if timer["summary"] not in ids:
                raise ValueError("Missing interval summary")
        result[mode] = timer
    plan = canvas.options.get("timerStorage")
    if plan:
        result["storage"] = bind_storage(canvas, config, plan)
        result["storage"]["group"] = require(result["storage"]["group"], ids)
    result["settings"] = {}
    for name in ("loops", "work", "rest"):
        source = config["settings"][name]
        if plan:
            field = plan["fields"][name]
            source = dict(source, min=field["min"], max=field["max"])
        row = read_setting(canvas, source)
        if plan:
            row.update(value=field["value"], preset=field["preset"])
        row["summary"] = "summary-" + row["text"]
        if row["summary"] not in ids:
            raise ValueError("Missing timer summary")
        row["text"] = require(row["text"], ids)
        for key in ("up", "down"):
            row[key] = require(row[key], buttons)
        result["settings"][name] = row
    result["labels"] = {}
    for key, label in config["labels"].items():
        if label not in canvas.text.table:
            raise ValueError("Unbound timer label " + label)
        result["labels"][key] = canvas.text.table[label]
    if "chimes" in canvas.options:
        result["chimes"] = canvas.options["chimes"]
    view["timers"] = result
