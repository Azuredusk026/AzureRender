"""Join collaboration selectors to the episode master, eligibility code and XP tables."""
from datetime import datetime
from hashlib import sha256
import re

from unity_episodes import _one
from unity_launch import _code


def calendar(util, definitions):
    if "DateTime.Now." not in util:
        return []
    keys = _one(re.findall(r"DateTime\.Now\.IsBetween\(MyDefine\.(\w+),MyDefine\.(\w+)\)", util), "campaign dates")
    values = []
    for field in keys:
        raw = _one(re.findall(r"DateTime"+field+r"=newDateTime\(([\d,]+)\);", definitions), "calendar constant")
        values.append(datetime(*map(int, raw.split(","))).strftime("%Y%m%d%H%M%S"))
    if values[0] >= values[1]:
        raise ValueError("Invalid campaign range")
    return values


def boundaries(levels, service):
    until, maximum = _one(re.findall(
        r"FinishReadMainEpisodeNumber<(\d+)f\)\{[^{}]*CalculateTargetLevelNecessaryExp\(_masterDataLoader,(\d+)\)",
        levels), "main XP limit")
    pause = _one(re.findall(r"FinishReadMainEpisodeNumber==(\d+)f\)\{[^{}]*?Lock\(\);", service), "pause")
    resume = _one(re.findall(r"FinishReadMainEpisodeNumber==(\d+)f\)\{[^{}]*?Unlock\(\);", service), "resume")
    if not 0 < int(pause) < int(until) <= int(resume) or int(maximum) <= 1:
        raise ValueError("Inconsistent episode boundaries")
    return dict(untilEpisode=int(until), maximum=int(maximum), pause=int(pause), resume=int(resume))


def series(chapters, kind, data, rule):
    members = sorted((q["episode"], i) for i, q in enumerate(chapters, 1) if q["type"] == kind)
    if not members or [n for n, _ in members] != list(range(1, len(members)+1)):
        raise ValueError("Invalid special sequence " + kind)
    costs = [float(x) for x in data.get("nextLevelNecessaryExpArray", [data.get("nextLevelNecessaryExp", 0)])]
    if not costs or any(not 0 < x <= 1e7 for x in costs):
        raise ValueError("Invalid special experience costs")
    if "LastReadEpisodeNumber+1" in rule:
        limit = _one(re.findall(r"LastReadEpisodeNumber<(\d+)&&\w+\.LevelData\.CurrentLevel>=\w+\.LastReadEpisodeNumber\+1",
                                rule), "serial limit")
        if int(limit) != len(members) or "LastReadEpisodeNumber==0" not in rule:
            raise ValueError("Inconsistent sequential unlock limit")
        levels = list(range(1, len(members)+1))
    else:
        level = int(_one(re.findall(r"LevelData\.CurrentLevel>=(\d+)", rule), "special threshold"))
        levels = [level] * len(members)
        if "LastReadEpisodeNumber==0" in rule:
            levels[0] = 1
    if max(levels) != len(costs)+1:
        raise ValueError("Level costs do not match the special episode rules")
    return [i for _, i in members], costs, levels


def special_plan(index, master):
    paths = index.spec["special"]
    project = index.project

    def script(path):
        path = path.resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected a local collaboration script")
        raw = project.read(path)
        index.inputs[project.relative(path)] = sha256(raw).hexdigest()
        return _code(raw.decode("utf-8-sig"))

    config = {role: project.root / key for role, key in paths.items()}
    service, levels, definitions, messages = [script(config[q]) for q in ("service", "levels", "defines", "messages")]
    cap = boundaries(levels, service)
    eligibility = service.partition("boolIsPossibleReadNextSpecialEpisodeNumber(){")[2].split("publicint", 1)[0]
    cases = re.split(r"caseCollaborationType\.(\w+):", eligibility)
    rules = dict(zip(cases[1::2], cases[2::2], strict=True))
    fields = dict(re.findall(r"CollaborationType\.(\w+)=>[\w.]+CollaborationSaveData\.(\w+)\.LevelData,", service))
    kinds = re.findall(r"CollaborationType\.(\w+)=>ScenarioType\.(\w+),", service)
    parameters = index.read("economy")
    result = []
    for key, kind in kinds:
        if kind == master["chapters"][master["episodes"]["main"][0]-1]["type"]:
            continue
        if key not in rules or key not in fields or fields[key] not in parameters:
            raise ValueError("Missing collaboration rule or experience table " + key)
        cls = _one(re.findall(r"private(Special"+key+r"Util)_\w+=", service), "campaign behaviour")
        code = script(config["defines"].with_name(cls+".cs"))
        condition = code.partition("boolIsUnlocked(){")[2].split("publicoverride", 1)[0]
        unlock = int(_one(re.findall(r"FinishReadMainEpisodeNumber>=(\d+)f", condition), "main requirement"))
        if not 0 < unlock <= len(master["episodes"]["main"]):
            raise ValueError("Missing required main episode")
        period = calendar(code, definitions)
        if ("IsValidPeriod()" in condition) != bool(period):
            raise ValueError("Unresolved special calendar condition")
        ids, costs, required = series(master["chapters"], kind, parameters[fields[key]], rules[key])
        cue = _one(re.findall(r"caseCollaborationType\."+key+r":type=\w+\.AnnounceType\.(\w+);", service), "start cue")
        label = _one(re.findall(r'caseAnnounceType\.'+cue+r':PlaySetup\([^;]*?"(\w+)"\);', messages), "start label")
        if label not in master["text"]:
            raise ValueError("Missing campaign translation")
        result.append(dict(key=key, chapters=ids, thresholds=costs, levels=required, unlock=unlock, label=label,
                           period=period, optIn=".IsValid.Value" in code))
    if not result or {x["key"] for x in result} != rules.keys() or len(result) != len(rules):
        raise ValueError("Incomplete collaboration dispatch table")
    return dict(cap=cap, series=result)
