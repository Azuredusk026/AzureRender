"""Extract a bounded launch protocol from Unity scene identities and literal async operations."""
from __future__ import annotations

from hashlib import sha256
from pathlib import Path
import re


_TOKEN = re.compile(r'//[^\r\n]*|/\*.*?\*/|@"(?:[^"]|"")*"|"(?:\\.|[^"\\])*"|'
                    r"'(?:\\.|[^'\\])*'|[a-zA-Z_]\w*|[0-9]+(?:\.[0-9]+)?[fFdD]?|\S", re.S)
_ID = r"[a-zA-Z_]\w*"
_SEC = r"([0-9]+(?:\.[0-9]+)?)[fFdD]?"


def _code(text):
    def clean(token):
        if token.startswith(("//", "/*")):
            return ""
        if token.startswith(("'", '"', '@"')) and not re.fullmatch(r'"[^"\\\r\n()]*"', token):
            return '"?"'
        return token
    return "".join(clean(m[0]) for m in _TOKEN.finditer(text))


def _only(pattern, source):
    results = list(re.finditer(pattern, source))
    if len(results) != 1:
        raise ValueError("Missing or ambiguous launch operation: " + pattern)
    return results[0]


def _entry(source):
    handle = _only(r'SceneLoadHandle(' + _ID + r')=SceneLoader\.LoadSceneAsync\("([^"]+)",'
                   r'autoActivate:false\);', source)
    name = re.escape(handle[1])
    ready = _only(name + r"\.IsReady\b", source)
    minimum = _only(r"float(" + _ID + r")=Mathf\.Max\(0[fF]?," + _SEC + r"-" + _ID + r"\);", source)
    wait = _only(r"TimeSpan\.FromSeconds\(" + re.escape(minimum[1]) + r"\)", source)
    finish = _only(r"\.FinishDirection\(", source)
    delay = _only(r"TimeSpan\.FromSeconds\(" + _SEC + r"\)", source[finish.end():])
    complete = _only(r"\.IsFinishDirection\(", source)
    activate = _only(name + r"\.Activate\(\);", source)
    if not (handle.end() < ready.start() < minimum.start() < wait.start() < finish.start()
            < finish.end()+delay.start() < complete.start() < activate.start()):
        raise ValueError("Invalid deferred activation order")
    seconds, guard = float(minimum[2]), float(delay[1])
    if not 0 <= seconds <= 120 or not 0 <= guard <= 120:
        raise ValueError("Unbounded scene duration")
    return handle[2], seconds, guard


def itinerary(scenes, sources, target):
    """This protocol explicitly supports two additive operations and one deferred swap."""
    ordered = sorted(scenes, key=lambda scene: scene["buildIndex"])
    if not ordered or [s["buildIndex"] for s in ordered] != list(range(len(ordered))):
        raise ValueError("Expected unique scene build indices")
    names = {row["name"]: row for row in ordered}
    if (len(names) != len(ordered) or len({r["guid"] for r in ordered}) != len(ordered)
            or not all(re.fullmatch("[0-9a-f]{32}", s["guid"] or "") for s in ordered)):
        raise ValueError("Invalid or duplicate scene identifiers")
    start, entry, handle = (_code(sources[k]) for k in ("start", "entry", "handle"))
    adds = re.findall(r'awaitSceneLoader\.LoadSceneAdditiveAsync\("([^"]+)"\);', start)
    if len(adds) != 2 or start.count(".LoadScene") != len(adds) or entry.count(".LoadSceneAsync(") != 1:
        raise ValueError("Unsupported additive scene order")
    content, minimum, guard = _entry(entry)
    transition = _only(r'awaitSceneManager\.LoadSceneAsync\("([^"]+)"\);awaitUniTask\.NextFrame\(\);'
                       r'(' + _ID + r')=SceneManager\.LoadSceneAsync\(' + _ID + r'\);\2\.allowSceneActivation='
                       + _ID + r';', handle)[1]
    request = [ordered[0]["name"], *adds, content, transition]
    if (len(set(request)) != len(request) or not set(request) <= names.keys()
            or names[content]["source"] != target or handle.count(".LoadSceneAsync(") != 2):
        raise ValueError("Missing, repeated or mismatched launch scene")
    activation = [*request[:-2], transition, content]
    levels = []
    for name, stage in zip(activation, ("boot", "assets", "entry", "transition", "content")):
        row = {k: names[name][k] for k in ("name", "source", "guid", "buildIndex")}
        row.update(stage=stage, asset="assets:/flow-" + str(row["buildIndex"]) + ".azurelevel")
        levels.append(row)
    return {"request": request, "activation": activation, "levels": levels, "minimumSeconds": minimum,
            "finishSeconds": guard}


def read_plan(project, scenes, sources, target):
    programs, dependencies = {}, {}
    for key in ("start", "entry", "handle"):
        path = (project.root / sources[key]).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected source program under Unity Assets")
        data = project.read(path)
        if len(data) > 1024 * 1024:
            raise ValueError("Source program exceeds size limit")
        programs[key] = data.decode("utf-8-sig")
        dependencies[project.relative(path)] = sha256(data).hexdigest()
    plan = itinerary(scenes, programs, target)
    auxiliary = {}
    for row in plan["levels"]:
        path = project.resolve({"guid": row["guid"]})
        if project.relative(path) != row["source"] or Path(path).suffix != ".unity":
            raise ValueError("Scene reference must match source metadata")
        if row["stage"] != "content":
            auxiliary[row["stage"]] = project.objects(path)
    plan["sources"] = dependencies
    return plan, auxiliary


def special_finish(program, rule, chapters):
    """Find the first unplayed episode that selects a different authored loading direction."""
    field, value = (re.escape(rule[k]) for k in ("field", "value"))
    match = _only(r"if\((?:\w+\.)*" + field + r"==([0-9]+)[fF]?\)\{\w+=(?:\w+\.)*" + value + r";\}",
                  _code(program))
    index = int(match[1])
    rows = sorted((c for c in chapters if c["type"] == rule["category"] and c["episode"] <= index),
                  key=lambda row: row["episode"])
    if not 1 <= index <= 4096 or [row["episode"] for row in rows] != list(range(1, index + 1)):
        raise ValueError("Incomplete episode predicate")
    return {"next": index, "ids": [row["id"] for row in rows]}
