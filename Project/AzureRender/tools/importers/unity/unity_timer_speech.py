"""Extract the timer's ordered, weighted dialogue rules and episode ranges from C# and Master tables."""
from __future__ import annotations

from hashlib import sha256
from pathlib import Path
import re

from unity_launch import _code
from unity_master import number


def _one(values, context):
    values = list(values)
    if len(values) != 1:
        raise ValueError("Missing or ambiguous timer selection " + context)
    return values[0]


def timer_routes(source):
    programs = []
    for enum in ("PomodoroService.PomodoroType", "CountupService.CountupTimerType"):
        pairs = re.findall(re.escape(enum) + r"\.(\w+)=>_pomodoroVoiceSelector\.(\w+)\(\)", _code(source))
        if len(pairs) != 3 or set(dict(pairs)) != {"Work", "Break", "Complete"}:
            raise ValueError("Incomplete timer voice routing")
        programs.append(dict(pairs))
    if programs[0] != programs[1]:
        raise ValueError("Divergent timer voice routes")
    return dict(zip(("begin", "rest", "finish"), (programs[0][k] for k in ("Work", "Break", "Complete"))))


def dispatch(source, method):
    code = _code(source)
    variables = re.findall(r"privateITalkSelector(\w+)=new(\w+)\(\);", code)
    names = dict(variables)
    body = _one(re.findall(r"ScenarioInfo" + re.escape(method)
                           + r"\(\)\{ITalkSelectortalkSelector=null;(.+?)if\(talkSelector!=null\)", code), method)
    arms = re.findall(r"if\((\w+)\.IsNeedPlayVoice\(\)\)\{talkSelector=\1;\}", body)
    expected = "else".join(f"if({key}.IsNeedPlayVoice()){{talkSelector={key};}}" for key in arms)
    if (not arms or expected != body or len(names) != len(variables)
            or not set(arms) <= names.keys() or len(set(arms)) != len(arms)):
        raise ValueError("Unsupported priority in timer voice selector " + method)
    return [names[key] for key in arms]


def _field(row, name):
    key = _one((k for k in row if k.lstrip("_").casefold() == name.casefold()), name)
    return row[key]


# Resolve only typed, side-effect-free bounds. C# is never executed.
_MODE = "SaveDataManager.Instance.PomodoroData.CurrentTimerMode==TimerMode.Countup"
_LOOP = "_pomodoroService.CurrentLoopCount.CurrentValue!=1"
_RUNNING = "_pomodoroService.IsTimerRunning()"
_CHANCE = "!ProbabilityUtility.IsOccurredInPercent(_voiceData.SelectionProbability)"


def _guard(code, table):
    body = _one(re.findall(r"boolIsNeedPlayVoice\(\)\{(.*?returntrue;)\}", code), "guard")
    if body == "returntrue;":
        return {}
    sides = re.findall(r"if\(([^{}]+)\)\{returnfalse;\}", body)
    if not sides or sides.pop() != _CHANCE or body.count("if(") != len(sides)+1:
        raise ValueError("Unsupported timer probability")
    binding = _one(re.findall(r"_voiceData=[^;]+\.GamePomodoroVoiceData\.(\w+);", code), "probability data")
    group = _field(table, binding)
    rule = {"chance": number(_field(group, "selectionProbability"), "voice probability", 0, 100)}
    if sides == [_MODE, "!_pomodoroService.IsLastPomodoroFinishedMidway"]:
        return dict(rule, when="midway")
    if sides == ["!" + _RUNNING, _LOOP, "(float)(currentValue*currentValue2)<_voiceData.JudgeLongMinutes"]:
        if not re.search(r"intcurrentValue=[\w.]+\.WorkMinutes.CurrentValue;intcurrentValue2=[\w.]+\.LoopCount.CurrentValue;", body):
            raise ValueError("Unknown planned work bound")
        condition, field = "plannedMin", "JudgeLongMinutes"
    elif (sides == ["num==0f", _LOOP + "&&" + _RUNNING, "num2>num3"]
          and "Mathf.Max(_timerCoreService.LastWorkEndTimeSeconds,0f)" in body
          and "floatnum2=Time.time-num;floatnum3=_voiceData.ContinuousMinutes*60f;" in body):
        condition, field = "gapMax", "ContinuousMinutes"
    elif len(sides) == 1 and "floatnum=Time.time-Mathf.Max(_timerCoreService.LastWorkStartTimeSeconds,0f);" in body:
        op, var = _one(re.findall(r"^num([<>])(\w+)\*60f$", sides[0]), "last work span")
        field = _one(re.findall(r"float" + var + r"=_voiceData\.(\w+);", body), "work span limit")
        condition = "spanMin" if op == "<" else "spanMax"
    elif len(sides) == 1 and "floatlastTimerTotalWorkHours=_timerCoreService.LastTimerTotalWorkHours;" in body:
        op = _one(re.findall(r"^lastTimerTotalWorkHours([<>])num$", sides[0]), "worked time")
        field = _one(re.findall(r"floatnum=_voiceData\.(\w+)/60f;", body), "work total limit")
        condition = "totalMin" if op == "<" else "totalMax"
    else:
        raise ValueError("Unsupported timer voice guard")
    return dict(rule, when=condition, seconds=60*number(_field(group, field), "voice minutes", 0, 1440*365))


def _pool(code, variable, kind, books):
    lo, hi = _one(re.findall(re.escape(variable) + r"\.Setup\((\d+),(\d+)\);", code), variable)
    group = [(i, b) for i, b in enumerate(books, 1) if b["type"] == kind]
    cues = [book["rows"][0].get("text") for _, book in group if book["rows"]]
    if (not group or [b["episode"] for _, b in group] != list(range(int(lo), int(hi)+1))
            or len(group) != len(set(cues)) or not all(cues)):
        raise ValueError("Invalid timer episode pool " + kind)
    return [i for i, _ in group]


def selector(source, table, books):
    code = _code(source)
    rule = _guard(code, table)
    counter, normal = _one(re.findall(r"ScenarioTypeGetScenarioType\(\)\{(?:if\(" + re.escape(_MODE)
                                     + r"\)\{returnScenarioType\.(\w+);\})?returnScenarioType\.(\w+);\}", code),
                           "scenario type")
    if not counter:
        var = _one(re.findall(r"int\w+=(\w+)\.GetNext\(\);\1\.UseNext\(\);", code), "single list")
        if rule.get("when") not in ("midway", "plannedMin"):
            raise ValueError("Single mode timer guard required")
        rule["interval"] = _pool(code, var, normal, books)
    else:
        for key, mode, kind in (("interval", "Pomodoro", normal), ("elapsed", "Countup", counter)):
            var = _one(re.findall(r"caseTimerMode\." + mode + r":\w+=(\w+)\.GetNext\(\);", code), mode)
            if "RemoveDuplicationVoice(localizeId);" not in code or var+".RemoveFromList(" not in code:
                raise ValueError("Missing cross-mode voice exclusion")
            rule[key] = _pool(code, var, kind, books)
    return rule


def timer_plan(index, catalog):
    spec = index.spec["timerSelectors"]

    def source(name):
        path = (index.project.root / name).resolve(strict=True)
        if path.suffix != ".cs" or not path.is_relative_to(index.project.assets):
            raise ValueError("Expected a timer selector within Unity Assets")
        buf = index.project.read(path)
        index.inputs[index.project.relative(path)] = sha256(buf).hexdigest()
        return buf.decode("utf-8-sig")

    service = _code(source(spec["service"]))
    if ("if(_currentLoopCount.Value>=SaveDataManager.Instance.PomodoroData.LoopCount.Value)"
            "{CompletePomodoroTimer().Forget();return;}switch(_currentPomodoroType)" not in service
            or "_isLastPomodoroFinishedMidway=true;" not in service):
        raise ValueError("Unsupported timer completion policy")
    root = source(spec["source"])
    table = index.read("timerSpeech")
    result = {"finishOnLastWork": True}
    for event, method in timer_routes(source(spec["actor"])).items():
        types = dispatch(root, method)
        rules = [selector(source(Path(spec["service"]).with_name(name+".cs")), table, catalog["chapters"])
                 for name in types]
        if "when" in rules[-1] or any("when" not in row for row in rules[:-1]):
            raise ValueError("Expected one final unconditional timer selector")
        result[event] = rules
    return result
