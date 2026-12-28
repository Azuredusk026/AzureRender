"""Check every readable story route against the published catalog and the Lua VM."""
import argparse
from collections import Counter
from datetime import datetime, timedelta
import json
from pathlib import Path

from catalog_evidence import Catalog, HERE, execute, literal


def catalog_rows(master, config):
    chapters = master["chapters"]
    seen = []
    for shelf in config["shelves"].values():
        if not shelf.get("selectSeries"):
            seen.extend(shelf["chapters"])
    excluded = set(config["excluded"])
    expected = [i for i, book in enumerate(chapters, 1) if book["id"] not in excluded]
    if sorted(seen) != expected or len(excluded)+len(expected) != len(chapters):
        raise ValueError("Inconsistent chapter coverage")
    return [chapters[i-1] for i in expected]


def line_coverage(master, config):
    reasons, silent = {}, {}
    spoken = 0
    for book in master["chapters"]:
        rows = [r for r in book["rows"] if r["op"] in ("Text", "VoiceText", "PomodoroVoiceText", "AddTextLoop")
                and r.get("text") in master["text"]]
        if book["id"] in config["excluded"]:
            if rows:
                raise ValueError("Excluded readable group " + book["id"])
            reasons[book["id"]] = "noLocalizedLine" if book["rows"] else "noRows"
            continue
        if not rows:
            raise ValueError("Unreadable book " + book["id"])
        for row in rows:
            key = row["text"]
            if master["voices"].get(key):
                spoken += 1
            elif any(c.isalnum() for text in master["text"][key].values() for c in text):
                raise ValueError("Missing voice for dialogue " + key)
            else:
                silent[row["line"]] = key
    return dict(excludedReasons=reasons, unvoicedLines=silent, spokenLines=spoken)


def _times(rows):
    fmt = "%Y%m%d%H%M%S"
    stamps = set()
    for row in rows:
        if row["op"] == "IfBetweenDateTime":
            first, last = [datetime.strptime(s, fmt) for s in row["args"][0].split("~")]
            if first > last:
                raise ValueError("Invalid date interval")
            for when in (first-timedelta(seconds=1), first, last, last+timedelta(seconds=1)):
                stamps.add(when.strftime(fmt))
    return sorted(stamps) or ["20000101000000"]


def paths(book, lines, options):
    rows = book["rows"]

    def walk(at, used, choices, stamp, visited):
        while 1 <= at <= len(rows):
            if (at, used) in visited or len(visited) >= 512:
                raise ValueError("Story cycle or excessive route in " + book["id"])
            visited = visited | {(at, used)}
            row = rows[at-1]
            op = row["op"]
            lines.add(row["line"])
            if op == "EndScenario":
                break
            if op in ("Selection", "TutorialSelection"):
                for number, item in enumerate(rows[at-1:], 1):
                    if item["op"] != op:
                        break
                    key = item["args"][1] if op == "TutorialSelection" else None
                    if key in used:
                        continue
                    lines.add(item["line"])
                    options.add(item["line"])
                    marked = used | {key} if key is not None else used
                    yield from walk(item["to"], marked, choices + [number], stamp, visited)
                return
            if op == "IfBetweenDateTime":
                lo, hi = row["args"][0].split("~")
                at = row["to"] if lo <= stamp <= hi else row["otherwise"]
            elif op in ("Jump", "StartTextLoop"):
                at = row["to"]
            else:
                if op == "StartSelectOnce":
                    used = frozenset()
                at += 1
        if not 1 <= at <= len(rows)+1:
            raise ValueError("Invalid jump in " + book["id"])
        yield dict(trace=choices, stamp=stamp)

    for instant in _times(rows):
        yield from walk(1, frozenset(), [], instant, set())


def verify(data, library):
    master, config = data.master, data.view["novel"]
    books = catalog_rows(master, config)
    coverage = line_coverage(master, config)
    lines, picks = set(), set()
    programs, by_kind, routes = [], Counter(), Counter()
    for book in books:
        cases = list(paths(book, lines, picks))
        if not cases:
            raise ValueError("No route for " + book["id"])
        kind = book["type"].split("_")[0]
        programs.append(dict(book=book, paths=cases))
        by_kind[kind] += 1
        routes[kind] += len(cases)
    all_rows = [r for b in books for r in b["rows"]]
    choices = {r["line"] for r in all_rows if r["op"] in ("Selection", "TutorialSelection")}
    if choices != picks or len(lines) != len(all_rows):
        raise ValueError("Unreachable option or row in the readable catalog")
    lookup = {key: {r["key"]: r for r in master[key]} for key in ("environments", "loops", "events", "skins")}
    lookup.update(voices=master["voices"], sounds=master["sounds"],
                  music={r["title"]: True for group in ("direction", "music") for r in master[group]})
    main = {master["chapters"][i-1]["id"]: True for i in master["episodes"]["main"]}
    cfg = dict(stage=dict(id=config["stage"]["id"]), directions=config["directions"], cover=config["cover"])
    code = data.runtime("progress")
    code += data.runtime("novel", "episodes", "special", "conversation", "direction", "scenario_effects")
    for k, value in (("cfg", cfg), ("data", lookup), ("rules", master["economy"]), ("testCases", programs),
                     ("main", main)):
        code += "local " + k + "=" + literal(value) + "\n"
    result = execute(library, code + (HERE / "replay_routes.lua").read_text("utf8"))
    if (result["routes"] != sum(routes.values()) or result["activeFlags"] != len(books)
            or result["credits"]*cfg["directions"]["credits"]["pages"] != result["creditPages"]):
        raise ValueError("Incomplete route replay")
    return dict(host="Lua/service", verifiedPublishedScripts=True, metrics=result, lines=len(lines),
                plannedBranches=len(choices), chapters=by_kind, routes=routes, excluded=config["excluded"],
                hashes=data.hashes, **coverage)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(Catalog(args.project), args.lua), indent=2))
