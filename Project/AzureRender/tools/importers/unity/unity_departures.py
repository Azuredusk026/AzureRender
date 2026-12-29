"""Compile timed absences from serialized thresholds, selector methods and story gates."""
from hashlib import sha256
from math import isfinite
from pathlib import Path
import re

from unity_costume import _body
from unity_launch import _code
from unity_master import number
from unity_timer_speech import _pool


def _one(pattern, text):
    matches = list(re.finditer(pattern, text))
    if len(matches) != 1:
        raise ValueError("Ambiguous departure rule " + pattern)
    return matches[0]


def _need(test):
    if not test:
        raise ValueError("Inconsistent departure selection")


def _percent(value):
    _need(0 <= value <= 100)
    return value


def settings(source, record):
    text = _code(source)
    values = {}
    for kind, key in re.findall(r"public(int|float)(\w+)[=;]", text):
        _need(key in record and key not in values)
        value = number(record[key], key) if kind == "int" else float(record[key])
        _need(isfinite(value) and 0 <= value <= 2**31-1)
        values[key] = value
    match = _one(r"boolIsNoonProbabilityTime\(DateTime(\w+)\)\{int(\w+)=\1.Hour;if\(\2>=(\d+)\)"
                 r"\{return\2<(\d+);\}returnfalse;\}", text)
    hours = [int(match[3]), int(match[4])]
    _need(0 <= hours[0] < hours[1] <= 24)
    return values, hours


def chance(script, method, values):
    fields = _one(r"float"+method+r"\(\)\{if\(!IsNoonProbabilityTime\(DateTime.Now\)\)"
                  r"\{return(\w+);\}return(\w+);}", _code(script))
    return [_percent(values[k]) for k in fields.groups()]


def residence(script, values):
    text = _code(script)
    bounds = _one(r"_stayMaxSeconds=(?:UnityEngine\.)?Random.Range\((\w+)\.(\w+),\1\.(\w+)\);", text)
    wait = _one(r"ReadyFinishState\([^()]+\)\{.*?WaitUntil\(\(\)=>Time.time-_startSeconds>\w+\.(\w+),", text)
    lo, hi = values[bounds[2]], values[bounds[3]]
    _need(0 < lo <= hi and values[wait[1]] > 0)
    return dict(stay=[lo, hi], force=values[wait[1]])


def options(script, values, catalog):
    block = _body(_code(script), "LotteryTakeSnack")
    groups = catalog["episodes"]["series"]
    guarded, choices = {}, {}
    for name, series, episode, field in re.findall(
            r"int(\w+)=\(\(SaveDataManager.Instance.CollaborationSaveData.(\w+)Data.LastReadEpisodeNumber>="
            r"(\d+)\)\?\w+\.(\w+):0\);", block):
        matches = [g for g in groups if g["key"] == series]
        _need(len(matches) == 1 and name not in guarded and 0 < int(episode) <= len(matches[0]["chapters"]))
        index = matches[0]["chapters"][int(episode)-1]
        _need(0 < index <= len(catalog["chapters"]))
        guarded[name] = dict(weight=values[field], requires=catalog["chapters"][index-1]["id"])
    enum, length, order = _one(r"Span<WeightProxyStruct<(\w+)>>(\w+)=stackallocWeightProxyStruct<\1>"
                               r"\[(\d+)\]\{([\w,]+)\};\w+=Lotteriea.WeightLottery\(\2.AsReadonly\(\)\).Target;",
                               block).group(1, 3, 4)
    for variable, category, expr in re.findall(r"WeightProxyStruct<"+enum+r">(\w+)=newWeightProxyStruct<"+
                                               enum+r">\("+enum+r"\.(\w+),([\w.]+)\);", block):
        _need(variable not in choices)
        if direct := re.fullmatch(r"\w+\.(\w+)", expr):
            entry = dict(weight=values[direct[1]])
        else:
            _need(expr in guarded)
            entry = guarded.pop(expr)
        _need(isinstance(entry["weight"], int))
        choices[variable] = dict(category=category, **entry)
    keys = order.split(",")
    _need(not guarded and len(keys) == len(choices) == int(length) and set(keys) == choices.keys()
          and len({q["category"] for q in choices.values()}) == len(keys)
          and any(q["weight"] and "requires" not in q for q in choices.values()))
    return [choices[key] for key in keys]


def voice_group(script, kind, books):
    text = _code(script)
    seq = _one(r"intTakeNextVoice\(\)\{int(\w+)=(\w+)\.GetNext\(\);\2\.UseNext\(\);return\1;\}", text)
    return _pool(text, seq[2], kind, books)


def sounds(script, audio):
    text = _code(script)
    body = _body(text, "PlayLeaveSeatKitchenSound")
    call = r"base\.Owner\.MotionSoundController\.(\w+)\(\);"
    cold = _one(r"if\(_isTakeColdDrink\)\{"+call+r"return;}", body)[1]
    count = int(_one(r"switch\(\(!IsTakeSnack\(\)\)\?.*?Random.Range\(0,(\d+)\)", body)[1])
    variants = re.findall(r"case(\d+):"+call+"break;", body)
    _need([int(i) for i, _ in variants] == list(range(count)) and count > 0)
    common = [key for _, key in variants]
    snack = _one(r"default:"+call+r"break;}", body)[1]
    walk = _one(r"IsEndAnimation\(\w+\)&&!base.Owner.MotionSoundController.(\w+)\(\)", text)[1]
    kitchen = _one(r"WaitUntil\(\(\)=>!base.Owner.MotionSoundController.(\w+)\(\)\);", text)[1]
    schedule = _one(r"_soundPlayAtSeconds=(?:UnityEngine\.)?Random.Range\(\(Time.time-_startSeconds\)\*"
                    r"([\d.]+)f,_stayMaxSeconds\*([\d.]+)f\);", text)
    scale = list(map(float, schedule.groups()))
    _need(0 <= scale[0] <= scale[1] <= 1 and walk in audio["predicates"])
    rule = audio["predicates"][kitchen]
    _need({cold, snack} <= set(rule["sequences"]) & audio["sequences"].keys()
          and set(common) <= audio["events"].keys()
          and all(set(audio["events"][key]["keys"]) <= set(rule["sounds"]) for key in common))
    return dict(cold=cold, snack=snack, common=common, walk=walk, kitchen=kitchen, scale=scale)


def _schedule(judge, far, data, fields):
    schedule = _code(judge)
    setup = _body(schedule, "Setup")
    _need(_body(schedule, "JudgeLeaveChairLotteries") == "JudgePrepareColdDrinkLeave();JudgeNormalLeaveChair();"
          and setup.count("JudgeNormalLeaveChair();") == 2
          and all(".OnComplete"+k+".Subscribe(" in setup for k in ("Pomodoro", "Countup"))
          and "_totalWorkMinutes>=_consideredLongWorkMinutes" in schedule
          and "_totalBreakMinutes>=_consideredLongBreakMinutes" in schedule
          and "(_timerCoreService.IsTimerRunning()||!_heroineService.IsNeedChangeWantTalk())" in schedule
          and "plan!=LeaveChairPlan.None&&plan!=LeaveChairPlan.PrepareColdDrink" in schedule)
    interval = fields[_one(r"Observable.Interval\(TimeSpan.FromMinutes\(\w+\.(\w+)\)\)", setup)[1]]
    _need(isinstance(interval, int) and interval > 0)
    thresholds = _body(schedule, "CalculateNormalLeaveChairThresholds").replace("UnityEngine.Random.", "Random.")
    work = _one(r"int(\w+)=\(_isSetupCompleted\?\w+\.(\w+):\w+\.(\w+)\);"
                r"int(\w+)=\(_isSetupCompleted\?\w+\.(\w+):\w+\.(\w+)\);"
                r"_consideredLongWorkMinutes=Random.Range\(\1,\4\+1\);", thresholds)
    rest = _one(r"_consideredLongBreakMinutes=Random.Range\(\w+\.(\w+),\w+\.(\w+)\+1\);", thresholds)

    def bounds(pair):
        lo, hi = (fields[k] for k in pair)
        _need(isinstance(lo, int) and isinstance(hi, int) and 0 < lo <= hi)
        return [lo, hi]

    def percent(name, target):
        block = _body(schedule, name)
        _need("!_timerCoreService.IsCurrentWorking()&&!_heroineService.IsLeaveChair()&&"
              "_plan==LeaveChairPlan.None" in block and "_plan="+target+";" in block)
        return _percent(fields[_one(r"ProbabilityUtility.IsOccurredInPercent\(\w+\.(\w+)\)", block)[1]])

    destination = _one(r"if\(!Lotteriea.True\(\w+\.(\w+)\(\),RandomType.Percent\)\)"
                       r"\{returnLeaveChairPlan.Sofa;}returnLeaveChairPlan.Far;", schedule)[1]
    food = _one(r"if\(!Lotteriea.True\(\w+\.(\w+)\(\),RandomType.Percent\)\)"
                r"\{\w+=\w+.None;return;}", _body(far, "LotteryTakeSnack"))[1]
    return dict(interval=interval*60, first=bounds(work.group(3, 6)), work=bounds(work.group(2, 5)),
                rest=bounds(rest.groups()), kitchen=chance(data, destination, fields), snack=chance(data, food, fields),
                normal=percent("JudgeNormalLeaveChair", "LotteryNormalLeaveChairPlan()"),
                cold=percent("JudgePrepareColdDrinkLeave", "LeaveChairPlan.PrepareColdDrink"))


def _voices(source, actor, far, choices, catalog):
    books = catalog["chapters"]

    def pool(cls, kind):
        indices = voice_group(source(cls), kind, books)
        _need(all(books[i-1]["rows"][0]["text"] in catalog["voices"] for i in indices))
        return indices

    # The call site's scenario type takes precedence over an unused selector getter.
    field, kind = _one(r"int(\w+)=(\w+)\.TakeNextVoice\(\);"
                       r"\w+.WantPlayVoiceTextScenario\(ScenarioType\.(\w+),\1\);", actor).group(2, 3)
    opening = pool(_one(r"privateITalkSelector"+field+r"=new(\w+)\(\);", actor)[1], kind)
    meal_field = _one(r"ScenarioInfo\w+=(\w+)\.TakeNextVoice\(_takeSnackType\);", far)[1]
    selector = source(_one(r"private(\w+)"+meal_field+r"=new\1\(\);", far)[1])
    target = r"returnnewScenarioInfo\(ScenarioType\.(\w+),(\w+)\.TakeNextVoice\(\)\);"
    special, kind_a, field_a, kind_b, field_b = _one(
        r"if\(\w+==\w+\.(\w+)\)\{"+target+"}"+target, selector).groups()
    _need(special in {q["category"] for q in choices})
    for category, kind, field in ((special, kind_a, field_a), (None, kind_b, field_b)):
        indices = pool(_one(r"private(\w+)"+field+r"=new\1\(\);", selector)[1], kind)
        for entry in choices:
            if (entry["category"] == special) == bool(category):
                entry["voices"] = indices
    return opening


def departure_plan(index, catalog):
    """All sources share the input manifest. Script references resolve only inside Assets."""
    project = index.project
    spec = index.spec["departures"]
    actor_path = (project.root / index.spec["timerSelectors"]["actor"]).resolve(strict=True)
    judge_path = (project.root / spec["judge"]).resolve(strict=True)
    folders = {actor_path.parent, judge_path.parent}

    def read(path):
        if path.suffix != ".cs" or not path.is_relative_to(project.assets):
            raise ValueError("Expected a departure script within Assets")
        buf = project.read(path)
        index.inputs[project.relative(path)] = sha256(buf).hexdigest()
        return _code(buf.decode("utf-8-sig"))

    def source(name):
        paths = [(p/(name+".cs")).resolve() for p in folders]
        matches = [p for p in paths if p.is_file()]
        _need(len(matches) == 1)
        return read(matches[0])

    actor, judge = read(actor_path), read(judge_path)
    data = source(_one(r"private(\w+)_leaveChairMasterData;", judge)[1])
    fields, hours = settings(data, index.read("drinks"))
    far, sofa = (source(spec[k]) for k in ("far", "sofa"))
    result = _schedule(judge, far, data, fields)
    choices = options(far, fields, catalog)
    voices = _voices(source, actor, far, choices, catalog)
    timeout = re.findall(r"WaitWithTimeout\(\(\)=>[^,]*,([\d.]+)f,", actor.split(
        "VoidPlayLeaveChairVoiceThenGo(", 1)[-1].split("voidResetLeaveChairState(", 1)[0])
    _need(len(timeout) == 3 and len(set(timeout)) == 1 and 0 < float(timeout[0]) <= 300)
    result["rarity"] = {key: _percent(value) for key, value in fields.items() if key.endswith("RareProbability")}
    result.update(voices=voices, timeout=float(timeout[0]), choices=choices, hours=hours,
                  far=residence(far, fields), sofa=residence(sofa, fields), audio=sounds(far, catalog["motionAudio"]))
    return result
