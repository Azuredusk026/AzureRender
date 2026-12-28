"""Compile the ordered scene service and an independent, clock-driven episode."""
from __future__ import annotations

from calendar import isleap
from datetime import date, datetime, timedelta
from hashlib import sha256
import re

from unity_launch import _code
from unity_source import local


def _one(rows, label):
    result = list(rows)
    if len(result) != 1:
        raise ValueError("Missing or ambiguous event " + label)
    return result[0]


def _find(pattern, text, label):
    return _one(re.finditer(pattern, text), label)


def _date(raw):
    values = list(map(int, raw.split(",")))
    if len(values) != 3:
        raise ValueError("Expected an event date")
    return date(*values).strftime("%Y%m%d")


def activation(source):
    """Only recognize the recovered controller's complete short-circuit guards."""
    code = _code(source)
    prefix = (r"boolIsActivateConditionMet\(\)\{if\(([\w.]+)\.IsFirstLogin\|\|\1\.IsNeedTutorial\)"
              r"\{returnfalse;\}if\(([\w.]+)\.NextEpisodeNumber==(\d+)f\)\{returnfalse;\}")
    guard = _find(prefix, code, "entry guards")
    result = dict(exclude=int(guard[3]), after=0)
    body = code[guard.end():]
    threshold = re.match(r"if\("+re.escape(guard[2])+r"\.NextEpisodeNumber<=(\d+)f\)\{returnfalse;\}", body)
    if threshold:
        result["after"] = int(threshold[1])
        body = body[threshold.end():]
    birthday = (r"int(\w+)=([\w.]+)\.BirthdayMonth;int(\w+)=\2\.BirthdayDay;"
                r"returnBirthdayUtility\.IsBirthdayToday\(\1,\3\);\}")
    if re.match(birthday, body):
        return dict(result, annual=True)
    period = re.match(r"DateTime(\w+)=newDateTime\(([\d,]+)\);DateTime(\w+)=newDateTime\(([\d,]+)\);"
                      r"if\(DateTime\.Now>=\1&&DateTime\.Now<\3\)\{returntrue;\}returnfalse;\}", body)
    if not period or period[1] == period[3] or _date(period[2]) >= _date(period[4]):
        raise ValueError("Expected a bounded half-open event period")
    return dict(result, period=[_date(period[2]), _date(period[4])])


def anniversary(utility, settings):
    source, form = _code(utility), _code(settings)
    leap = _find(r"\(month==(\d+)&&day==(\d+)&&!DateTime\.IsLeapYear\(date\.Year\)\)"
                 r"\?newDateTime\(date\.Year,(\d+),(\d+)\):newDateTime\(date\.Year,month,day\)",
                 source, "leap day")
    year = _find(r"returnday<=DateTime\.DaysInMonth\((\d{4}),month\);", form, "reference year")[1]
    if (not isleap(int(year)) or "if(month==0||day==0){returnfalse;}" not in source
            or not re.search(r"if\(IsBirthdaySet\(\)\)\{return;\}.*\.SetBirthday\(month,day\);"
                             r"[\w.]*SaveProfileData\(\);", form)):
        raise ValueError("Expected a one-time month and day setting")
    month, day, fallback_month, fallback_day = map(int, leap.groups())
    if (month, day) != (2, 29):
        raise ValueError("Expected a leap-day exception")
    return dict(reference=year, leap=date(int(year), month, day).strftime("%m%d"),
                fallback=date(int(year)+1, fallback_month, fallback_day).strftime("%m%d"))


def countdown(ai, controller):
    guard = _find(r"if\(DateTime\.Now\.Year!=(\d+)\|\|DateTime\.Now\.Month!=(\d+)\|\|DateTime\.Now\.Day!=(\d+)"
                  r"\)\{returnfalse;\}DateTime(\w+)=newDateTime\(([\d,]+)\);int(\w+)=(\d+);"
                  r"DateTime(\w+)=\4\.Subtract\(TimeSpan\.FromSeconds\(\6\)\);returnDateTime\.Now>=\8;",
                  _code(ai), "countdown arming")
    state = _code(controller)
    start = _find(r"(\w+)=newDateTime\(([\d,]+)\)\.Subtract\(TimeSpan\.FromSeconds\(([\d.]+)\)\);",
                  state, "countdown speech")
    day = datetime(*map(int, guard.groups()[:3]))
    end = datetime(*map(int, guard[5].split(",")))
    arm, seconds = int(guard[7]), float(start[3])
    if (end != day + timedelta(days=1) or start[2] != guard[5] or not 0 < seconds < arm <= 86400
            or not seconds.is_integer() or "if(DateTime.Now>="+start[1]+"){returntrue;}" not in state):
        raise ValueError("Inconsistent countdown bounds")
    data = _find(r"ScenarioType(\w+)=ScenarioType\.(\w+);[^;]*\.Scenario==\1&&\w+\.EpisodeNumber==(\d+)f\);"
                 r"[\w.]*StartReady\(\1,[\w.]+,[\w.]+\.Auto,isTalkLog:false", state, "countdown episode")

    def stamp(n):
        return (end-timedelta(seconds=n)).strftime("%Y%m%d%H%M%S")

    return dict(arm=stamp(arm), begin=stamp(seconds), end=stamp(0), scenario=data[2], episode=int(data[3]))


def event_book(books, scenario, episode):
    key = _one((i for i, row in enumerate(books, 1)
                if row["type"] == scenario and row["episode"] == episode), "chapter "+scenario)
    if not any(row.get("text") and row["op"] in ("Text", "VoiceText") for row in books[key-1].get("rows", [])):
        raise ValueError("Event has no readable body")
    return key


def _opening(code):
    start = _find(r"bool(\w+)=(\w+)\.CurrentType\.Value==LimitedTimeEventType\.(\w+);"
                  r"bool(\w+)=!\2\.\w+\._hasSeenOpening;if\(!\1\|\|!\4\)\{returnfalse;\}"
                  r"ScenarioType(\w+)=ScenarioType\.(\w+);int(\w+)=(\d+);[^;]*"
                  r"\.Scenario==\5&&\w+\.EpisodeNumber==\(float\)\7\);"
                  r"[\w.]*StartReady\(\5,[\w.]+,[\w.]+\.Auto,isTalkLog:false", code, "opening")
    return start[3], start[6], int(start[8])


def _interaction(event, controller, room, click):
    kind = _find(r"if\((\w+)==ScenarioType\.(\w+)\)\{string\w+=[\w.]+\.PlayingScenarioGroupID;",
                 controller, "completion")[2]
    if ("PlayedScenarioGroupIDs.Add(" not in controller or "SaveScenarioProgressData();" not in controller
            or not re.search(r"IsContainCurrentEvent\(LimitedTimeEventType\."+event+r"\)[^;]*"
                             r"\(includeSeen:false\)\.Any\(\)\)\{\w+=ScenarioType\."+kind+r";returntrue;", room)):
        raise ValueError("Expected an unread event interaction")
    # The click service uses either an enum directly or a local of that enum type.
    pattern = (r"(?:(?:ScenarioType(\w+)=ScenarioType\."+kind+r";))?ScenarioGroupData\w+=[^;]*"
               r"\.Scenario==([\w.]+)&&\w+\.EpisodeNumber==(\d+)f\);if\(\w+!=null\)\{"
               r"[\w.]*StartReady\(\2,[\w.]+,[\w.]+\.Auto,isTalkLog:false")
    ids = [int(m[3]) for m in re.finditer(pattern, click) if m[2] in (m[1], "ScenarioType."+kind)]
    return kind, _one(ids, "click target")


def calendar_plan(index, catalog, progression):
    project, spec = index.project, index.spec["calendarEvents"]

    def source(path):
        if path.suffix != ".cs" or not path.is_relative_to(project.assets) or path.stat().st_size > 1 << 20:
            raise ValueError("Expected an event script under Assets")
        code = project.read(path)
        index.inputs[project.relative(path)] = sha256(code).hexdigest()
        return code.decode("utf-8-sig")

    def file(key):
        return source((project.root / spec[key]).resolve(strict=True))

    scene = (project.root / spec["scene"]).resolve(strict=True)
    if scene.suffix != ".unity" or not scene.is_relative_to(project.assets):
        raise ValueError("Expected an event scene under Assets")
    docs = project.objects(scene)
    path = project.relative(scene)
    index.inputs[path] = project.dependencies[path]

    def find(*fields):
        return _one((q.data for q in docs.values() if q.kind == "MonoBehaviour"
                     and all(k in q.data for k in fields)), fields[0])

    def script(obj):
        return source(project.resolve(obj["m_Script"]))

    def controller(ref):
        return script(docs[local(ref)].data)

    field = spec["collection"]
    service = find(field)
    loop = (r"foreach\(\w+in"+re.escape(field)+r"\)\{if\((\w+)\.IsActivateConditionMet\(\)\)"
            r"\{(\w+)=\1;break;\}\}")
    _find(loop, _code(script(service)), "ordered first match")
    owner = find(spec["opening"], spec["countdown"])
    on_start = _opening(_code(controller(owner[spec["opening"]])))
    room, click = _code(file("room")), _code(file("interaction"))
    books, ordered, visited = catalog["chapters"], [], set()
    for ref in service[field]:
        code = controller(ref)
        event = _find(r"EventType\(\)\{returnLimitedTimeEventType\.(\w+);\}", _code(code), "type")[1]
        rule = activation(code)
        if (event in visited or rule["exclude"] != progression["gate"]["episode"]
                or rule["after"] >= len(progression["main"])):
            raise ValueError("Inconsistent event priority or chapter bounds")
        visited.add(event)
        if event == on_start[0]:
            mode, (kind, number) = "arrival", on_start[1:]
        else:
            mode, (kind, number) = "tap", _interaction(event, _code(code), room, click)
        ordered.append(dict(rule, key=event, source=local(ref), mode=mode, index=event_book(books, kind, number)))
    if on_start[0] not in visited or sum(bool(row.get("annual")) for row in ordered) != 1:
        raise ValueError("Missing scheduled opening or recurring event")
    timer = countdown(script(owner), controller(owner[spec["countdown"]]))
    timer["index"] = event_book(books, timer.pop("scenario"), timer.pop("episode"))
    if len({timer["index"], *(row["index"] for row in ordered)}) != len(ordered)+1:
        raise ValueError("Conflicting event chapters")
    tutorial = _one((b["id"] for b in books if b["type"] == spec["tutorial"]), "tutorial")
    return dict(ordered=ordered, countdown=timer, tutorial=tutorial,
                anniversary=anniversary(file("utility"), file("settings")))
