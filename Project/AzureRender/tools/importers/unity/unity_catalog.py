"""Transform optional, versioned Master bindings into portable runtime datasets."""
from __future__ import annotations

from collections import defaultdict
from hashlib import sha256
import json
from pathlib import Path
import re

from unity_audio_catalog import publish_audio
from unity_master import MasterIndex, number, unique
from unity_source import write_json
from unity_story import compile_story
from unity_ui_text import LOCALES, localization_table


def _preferences(index):
    result = []
    for source in index.spec.get("settings", ()):
        name = Path(source["source"])
        if name.is_absolute() or name.suffix != ".cs" or ".." in name.parts:
            raise ValueError("Expected a settings declaration in Assets")
        path = index.project.root / name
        data = index.project.read(path)
        index.inputs[index.project.relative(path)] = sha256(data).hexdigest()
        body = re.sub(r"/\*.*?\*/|//[^\n]*", "", data.decode("utf-8-sig"), flags=re.S)
        fields = re.findall(r"\bpublic\s+(\w+(?:<\w+>)?)\s+(\w+)\s*(?:;|=[^>;][^;]*;)", body)
        omit = set(source.get("ignore", []))
        if not fields or omit - {k for _, k in fields}:
            raise ValueError("Settings declaration changed: " + name.name)
        for kind, field in fields:
            if field in omit:
                continue
            match = re.fullmatch(r"(?:Serializable)?ReactiveProperty<(\w+)>", kind)
            result.append({"name": field, "type": match[1] if match else kind})
    unique(result, "name", "settings")
    return result


def _economy(source):
    experience, points = source["LevelUpInfoData"], source["PointUpInfoData"]
    def rate(data, prefix):
        return {name: number(data["pomodoro" + prefix + "Base" + key], name, 1)
                for key, name in (("Minutes", "minutes"), ("Max", "award"), ("MaxHour", "hours"))}
    return {"xp": rate(experience, "Exp"), "points": rate(points, "Point"),
            "thresholds": [number(x, "threshold", 1) for x in experience["nextLevelNecessaryExpArray"]],
            "after": number(experience["nextLevelNecessaryExpBase"], "base", 1)}


def _work_talk(source):
    probability = float(source["maxTalkProbability"])
    if not 0 <= probability <= 1:
        raise ValueError("Invalid choice conversation probability")
    seconds = number(source["_pomodoroChoiceTalkAvailableTimeMinutes"], "choice duration", 0, 1440) * 60
    return {"ramp": number(source["maxWorkedMinutes"], "worked minutes", 1, 1440) * 60,
            "seconds": seconds, "maximum": probability}


def _translations(index, clips):
    strings = index.read("strings")
    values = localization_table([{"objects": [{"data": {"rows": strings}}]}])
    unique(strings, "ID", "strings")
    if len(values) != len(strings):
        raise ValueError("Every localization record needs a key and language columns")
    by_name = defaultdict(set)
    for clip in clips.values():
        if clip["role"] == "voice":
            by_name[clip["name"]].add(clip["asset"])
    voices, missing = {}, {}
    for entry in strings:
        key, name = entry["ID"], entry.get("Voice")
        if not name:
            continue
        if len(by_name[name]) == 1:
            voices[key] = next(iter(by_name[name]))
        elif not by_name[name]:
            missing[key] = name
        else:
            raise ValueError("Ambiguous voice clip " + name)
    return values, voices, missing


def _mix_volumes(index, name):
    result = {}
    for field, value in index.read(name).items():
        if field.startswith("m_") or not field.endswith("Volume"):
            continue
        parsed = float(value)
        if not 0 <= parsed <= 1:
            raise ValueError("Volume outside [0, 1]: " + field)
        result[field[:-6]] = parsed
    return result


def _song_index(index, name, clips):
    result = []
    for row in index.read(name):
        guid = row["AudioClip"]["guid"].lower()
        if guid not in clips:
            raise ValueError("Unknown music clip " + guid)
        result.append({"title": row["Title"], "asset": clips[guid]["asset"], "guid": guid,
                       "id": str(row.get("UUID") or guid), "manual": str(row.get("IsManualUnlock", 0)) == "1"})
    return result


def compile_catalog(project, value, spec, output):
    """Preserve the complete provenance index outside the memory-bounded Lua view."""
    index = MasterIndex(project, value["masterData"], spec)
    tables = spec["tables"]
    catalog = {"version": 1, "settings": _preferences(index)}
    clips = publish_audio(project, value["audio"], output)
    if "skins" in tables:
        catalog.update(index.inventory())
    if "environments" in tables:
        catalog.update(index.environment(clips))
    for key, column in (("interaction", "AmbientSeSound"), ("system", "SeSound"), ("timer", "SeSound")):
        if key in tables:
            catalog[key] = index.sounds(clips, key, column)
    for name in ("music", "direction"):
        if name in tables:
            catalog[name] = _song_index(index, name, clips)
    for key in ("mix", "effectVolume"):
        if key in tables:
            catalog[key] = _mix_volumes(index, key)
    if spec.get("motionAudio"):
        from unity_motion_audio import audio_plan
        catalog["motionAudio"] = audio_plan(index, catalog)
    if "economy" in tables:
        catalog["economy"] = _economy(index.read("economy"))
    if "smallTalk" in tables:
        catalog["talkInterval"] = number(index.read("smallTalk")["intervalMinutes"], "talk interval", 0, 1440) * 60
    if "farewell" in tables:
        catalog["farewell"] = index.read("farewell")
    if "workTalk" in tables:
        catalog["choiceTalk"] = _work_talk(index.read("workTalk"))
    text, voices, missing = _translations(index, clips) if "strings" in tables else ({}, {}, {})
    languages = [lan for lan in LOCALES.values() if any(lan in t for t in text.values())]
    if "languages" in index.enums:
        codes = index.enums["languages"]
        if len(languages) != len(codes) - 1 or not all(codes.get(i) for i in range(1, len(codes))):
            raise ValueError("Source languages and string columns disagree")
    catalog.update(text=text, voices=voices, languages=languages)
    story = compile_story(index, text) if "chapters" in tables else {}
    entries = story.get("chapters", [])
    chapters = {g["id"] for g in entries}
    for item in catalog.get("skins", []) + catalog.get("environments", []):
        rule = item["access"]
        if rule["kind"] == "story" and rule["chapter"] not in chapters:
            raise ValueError("Unknown story requirement " + rule["chapter"])
    catalog["chapters"] = entries
    if spec.get("timerSelectors"):
        from unity_timer_speech import timer_plan
        catalog["timerSpeech"] = timer_plan(index, catalog)
    if spec.get("episodes"):
        from unity_episodes import episode_plan
        catalog["episodes"] = episode_plan(index, catalog)
        if spec.get("special"):
            from unity_special import special_plan
            catalog["episodes"].update(special_plan(index, catalog))
    if spec.get("departures"):
        from unity_departures import departure_plan
        catalog["departures"] = departure_plan(index, catalog)
    if any(row["op"] == "PlaySE" for book in entries for row in book["rows"]):
        from unity_novel import sound_cues
        catalog["sounds"] = sound_cues(entries, clips)
    counts = {k: len(data) for k, data in catalog.items() if isinstance(data, list)}
    counts.update(audio=len(clips), audioFiles=len({c["asset"] for c in clips.values()}),
                  strings=len(text), voices=len(voices), missingVoices=len(missing),
                  windows=sum("window" in row for row in catalog.get("environments", [])),
                  storyTypes=len({g["type"] for g in entries}), branches=story.get("branches", 0),
                  commands=sum(len(g["rows"]) for g in entries) + len(story.get("unassigned", [])))
    document = {"schemaVersion": 1, "value": catalog}
    payload = json.dumps(document, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode("utf8") + b"\n"
    if len(payload) > 4 * 1024 * 1024:
        raise ValueError("Master dataset exceeds the Lua data budget")
    output.joinpath("master-runtime.azluadata").write_bytes(payload)
    report = {"schemaVersion": 1, "kind": "AzureRender.UnityMasterCatalog",
              "counts": counts, "audio": clips, "missingVoices": missing, "inputs": index.inputs,
              "table": "assets:/master-runtime.azluadata", "sha256": sha256(payload).hexdigest(),
              "story": {k: v for k, v in story.items() if k != "chapters"},
              "emptyChapters": [g["id"] for g in entries if not g["rows"]],
              "enums": index.enums, "bytes": len(payload)}
    write_json(output / "master-index.json", report)
    return report
