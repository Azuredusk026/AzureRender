"""Compile authored command streams into bounded, chapter-local instruction tables."""
from collections import defaultdict
import math

from unity_master import number, unique


def _number(value, fallback):
    result = float(value) if value not in (None, "") else fallback
    if not math.isfinite(result):
        raise ValueError("Non-finite instruction argument")
    return result


def validate_loops(rows):
    """Only complete, contiguous voice groups can own a selection loop."""
    count = 0
    for row in rows:
        if row["op"] == "AddTextLoop":
            if not row.get("text"):
                raise ValueError("Loop voice requires localized text")
            count += 1
        elif row["op"] == "StartTextLoop":
            target = row["to"]
            if not count or not 1 <= target <= len(rows) or rows[target - 1]["op"] != "Selection":
                raise ValueError("Missing loop text or exit selection")
            low, high, show = (_number(row["args"][n], -1) for n in (0, 1, 3))
            if not 0 <= low <= high <= 600 or not 0 <= show <= 600:
                raise ValueError("Invalid dialogue loop delay")
            count = 0
        elif count:
            raise ValueError("Incomplete dialogue loop")
    if count:
        raise ValueError("Missing loop entry")


def compile_story(index, strings):
    groups = index.read("chapters")
    unique(groups, "ID", "chapters")
    chapters = {}
    for group in groups:
        key = group["ID"]
        chapters[key] = {"id": key, "type": index.symbol("chapters", group["Scenario"]),
                         "episode": number(group.get("EpisodeNumber", 0), "episode", -1),
                         "level": number(group.get("UnlockLevel", 0), "level", -1),
                         "requires": group.get("UnlockStoryEpisode", "None"),
                         "timing": group.get("PlayTiming", "None"), "content": group.get("ContentType", "None"),
                         "title": group.get("TitleLocalizationID", ""), "subtitle": group.get("SubtitleLocalizationID", ""),
                         "args": [group.get("Arg" + str(n), "0") for n in (1, 2, 3)], "rows": []}
    normalized = defaultdict(list)
    for key in strings:
        normalized[key.strip()].append(key)
    missing, repaired, unmapped = [], [], []
    branches = 0
    for line, source in enumerate(index.read("commands")):
        chapter = source["ScenarioGroupID"]
        op = index.symbol("commands", source["Command"])
        row = {"line": line, "op": op, "id": source["ID"],
               "args": [source.get("Arg" + str(n), "0") for n in (1, 2, 3, 4)]}
        for field, column, default in (("body", "BodyMotion", -1), ("face", "FacialMotion", -1),
                                       ("talker", "Talker", 0), ("ease", "LookEaseType", 0)):
            if column in source:
                row[field] = number(source[column], field, -1)
        row["scale"] = _number(source.get("LookScale"), 1)
        row["speed"] = _number(source.get("LookSpeedSeconds"), 0)
        key = source.get("LocalizationID")
        if key and key != "0":
            if key in strings:
                row["text"] = key
            elif len(normalized[key.strip()]) == 1:
                row["text"] = normalized[key.strip()][0]
                repaired.append({"line": line, "from": key, "to": row["text"]})
            else:
                missing.append({"line": line, "key": key})
        if chapter in chapters:
            chapters[chapter]["rows"].append(row)
        else:
            unmapped.append(dict(row, group=chapter))
    for key, group in chapters.items():
        if group["requires"] not in chapters and group["requires"] not in ("None", "0", ""):
            raise ValueError("Unknown prerequisite for " + key)
        labels = defaultdict(list)
        for n, row in enumerate(group["rows"], 1):
            labels[row["id"]].append(n)
        for row in group["rows"]:
            edges = {"Selection": {"to": 0}, "TutorialSelection": {"to": 0}, "Jump": {"to": 0},
                     "IfBetweenDateTime": {"to": 2, "otherwise": 3}, "StartTextLoop": {"to": 2}}
            for name, position in edges.get(row["op"], {}).items():
                target = row["args"][position]
                if len(labels[target]) != 1:
                    error = "Ambiguous" if labels[target] else "Unknown"
                    raise ValueError(f"{error} branch in {key} at {row['line']}: {target}")
                row[name] = labels[target][0]
                branches += 1
        validate_loops(group["rows"])
    return {"chapters": list(chapters.values()), "branches": branches, "unassigned": unmapped,
            "missingText": missing, "normalizedKeys": repaired}
