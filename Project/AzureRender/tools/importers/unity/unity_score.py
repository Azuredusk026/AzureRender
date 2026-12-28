"""Bind authored music and ambience to distinct transient playback slots."""
from __future__ import annotations

import re

from unity_launch import _code


_MUSIC = {"PlayBGM", "TalkLogOnlyPlayBGM", "ChangeVolumeBGM"}
_FLOAT = r"(\d+(?:\.\d+)?)f?"


def _number(raw, label, maximum=600):
    try:
        value = float(raw)
    except (ValueError, TypeError) as error:
        raise ValueError("Invalid score " + label) from error
    if not 0 <= value <= maximum:
        raise ValueError("Invalid score " + label)
    return value


def _defaults(reader):
    source = _code(reader)

    def literal(pattern):
        matches = set(re.findall(pattern, source))
        if len(matches) != 1:
            raise ValueError("Missing or ambiguous score default: " + pattern)
        return matches.pop()

    def number(pattern):
        return _number(literal(pattern), "default")

    return {
        "once": literal(r'boolisLoop=_playingScenarioGroupID!="([^"]+)";'),
        "volume": number(r"if\(volumeRatio==0f?\)\{volumeRatio=" + _FLOAT + ";"),
        "fade": number(r"if\(fadeSeconds==0f?\)\{fadeSeconds=" + _FLOAT + ";"),
        "switch": number(r"FadeFromCurrentVolume\(_playingMusicData\.AudioClipName," + _FLOAT + ",0f?,callback"),
        "ambient": number(r"arg=\(\(arg!=0f?\)\?Mathf.Clamp\(arg,0f?,1f?\):" + _FLOAT + r"\);"),
        "bedFade": number(r"\.Fade\(playMusicData\.AudioClipName," + _FLOAT + ",0f?,volumeRatio"),
    }


def _one(items, role, key):
    rows = list(items)
    if len(rows) != 1:
        raise ValueError(f"Missing or ambiguous {role} cue: {key}")
    return rows[0]


def score_plan(reader, master, audio, tracks, first):
    defaults = _defaults(reader)
    cues, beds = {}, []
    for book in master["chapters"]:
        depth = 0
        for command in book["rows"]:
            op = command["op"]
            if op not in _MUSIC and op not in {"PlayAmbientBGM", "PlayMusicServiceBGM"}:
                continue
            key, level, start, fade = command["args"]
            index = str(command["line"])
            if index in cues:
                raise ValueError("Duplicate score line " + index)
            if op == "PlayMusicServiceBGM":
                position = _one((i for i, track in enumerate(tracks, 1) if track["title"] == key), "playlist", key)
                cues[index] = {"track": position}
                continue
            gain = min(1., _number(level, "gain"))
            if op == "PlayAmbientBGM":
                if not first or depth >= 32:
                    raise ValueError("Invalid ambient voice budget")
                asset, repeat = _one(((r["asset"], group == "loops") for group in ("loops", "events")
                                      for r in master[group] if r["key"] == key), "ambient", key)
                if depth == len(beds):
                    beds.append(first if depth == 0 else first + "-" + str(depth+1))
                cues[index] = dict(bed=beds[depth], asset=asset, gain=gain or defaults["ambient"],
                                   loop=repeat, fade=defaults["bedFade"], offset=0)
                depth += 1
                continue
            row = _one((r for group in ("music", "direction") for r in master[group] if r["title"] == key),
                       "music", key)
            if op == "ChangeVolumeBGM":
                cues[index] = dict(adjust=True, asset=row["asset"], gain=gain, fade=_number(start, "duration"))
                continue
            offset = _number(start, "offset", 86400)
            if not offset < float(audio[row["guid"]]["seconds"]):
                raise ValueError("Music offset exceeds source duration")
            cues[index] = dict(asset=row["asset"], offset=offset, gain=gain or defaults["volume"],
                               fade=_number(fade, "duration") or defaults["fade"], loop=book["id"] != defaults["once"])
    return {"fadePrevious": defaults["switch"], "cues": cues, "beds": beds}
