"""Compile linear asynchronous one-shot chains and source-scoped busy predicates."""
import re

from unity_launch import _code
from unity_costume import _body


def _one(pattern, code):
    rows = list(re.finditer(pattern, code))
    if len(rows) != 1:
        raise ValueError("Missing or ambiguous awaited sound operation: " + pattern)
    return rows[0]


def _steps(block, token, rules, keys):
    delay = r"awaitUniTask\.Delay\(TimeSpan\.FromSeconds\((\d+(?:\.\d+)?)\)"
    if token:
        delay += r",ignoreTimeScale:false,PlayerLoopTiming\.Update," + token
    delay += r"\);"
    plain = (r"(\w+)\(\);awaitUniTask\.WaitUntil\(\(\)=>!IsPlayingAmbientSe\(AmbientSeType\.(\w+)\),"
             r"PlayerLoopTiming\.Update,this\.GetCancellationTokenOnDestroy\(\)\);")
    steps = []
    while block:
        wait = re.match(delay, block)
        seconds = float(wait[1]) if wait else 0.0
        if wait:
            block = block[wait.end():]
        if token:
            call = re.match(r"awaitPlayAmbientSeAndWait\(AmbientSeType\.(\w+)," + token + r"\);", block)
            key = call[1] if call else None
        else:
            call = re.match(plain, block)
            key = call[2] if call else None
            if call and rules.get(call[1]) != {"keys": [key]}:
                raise ValueError("Sound playback and completion must use the same source")
        if not call or key not in keys or not 0 <= seconds <= 60 or len(steps) >= 64:
            raise ValueError("Unsupported sound sequence step")
        steps.append(dict(key=key, delay=seconds))
        block = block[call.end():]
    if not steps:
        raise ValueError("Missing sound sequence steps")
    return steps


def sequences(source, rules, keys):
    code = _code(source)
    result, predicates, flags = {}, {}, {}
    for name, routine in re.findall(r"publicvoid(\w+)\(\)\{(\w+)\(\)\.Forget\(\);}", code):
        method = _one(r"asyncUniTaskVoid" + routine + r"\(\)\{(\w+)=true;"
                      r"(?:CancellationToken(\w+)=this\.GetCancellationTokenOnDestroy\(\);)?"
                      r"try\{([^{}]*)}finally\{\1=false;}}", code)
        if name in rules or name in result or method[1] in flags:
            raise ValueError("Conflicting sequence trigger or busy flag")
        if method[2]:
            _one(r"asyncUniTaskPlayAmbientSeAndWait\(AmbientSeType(\w+),CancellationToken(\w+)\)"
                 r"\{PlayAmbientSe\(\1\);awaitUniTask\.Yield\(\2\);awaitUniTask\.WaitUntil\("
                 r"\(\)=>!IsPlayingAmbientSe\(\1\),PlayerLoopTiming\.Update,\2\);}", code)
        flags[method[1]] = name
        result[name] = _steps(method[3], method[2], rules, keys)
    probe = r"IsPlayingAmbientSe\(AmbientSeType\.(\w+)\)"
    observed = set()
    for name, body in re.findall(r"publicbool(\w+)\(\)\{((?:if\([^{}]+\)\{[^{}]+})?return[^{}]+;)}", code):
        if "IsPlayingAmbientSe(" not in body:
            continue
        wait, sounds = [], []
        if branch := re.fullmatch(r"if\(([^{}]+)\)\{return" + probe + ";}returntrue;", body):
            for clause in branch[1].split("&&"):
                if match := re.fullmatch("!" + probe, clause):
                    sounds.append(match[1])
                elif clause.startswith("!") and clause[1:] in flags:
                    wait.append(flags[clause[1:]])
                else:
                    raise ValueError("Unresolved audio activity guard")
            sounds.append(branch[2])
        elif single := re.fullmatch("return" + probe + ";", body):
            sounds.append(single[1])
        else:
            raise ValueError("Unsupported audio predicate")
        if name in predicates or not set(sounds) <= keys or len(wait) != len(set(wait)):
            raise ValueError("Invalid playback predicate")
        predicates[name] = dict(sounds=sounds, sequences=wait)
        observed.update(wait)
    if not result or observed != result.keys():
        raise ValueError("Unobserved sound sequence")
    return result, predicates


def refill(source, full):
    code = _code(source)
    minimum = _one(r"boolHasMinPourIntervalElapsed\(\)\{if\(_lastPourTimeSeconds<0f\)\{returntrue;}"
                   r"returnTime\.time-_lastPourTimeSeconds>=(\d+(?:\.\d+)?)f;}", code)[1]
    checks = [
        "boolIsEmpty(){return_drinkRemainAmount<=0;}",
        "boolIsNeedPourDrinks(){returnIsEmpty();}",
        "boolCanPrepareColdDrinkLeave(){returnGetOrDecideNextPourType()==NextPourType.Cold;}",
        "boolIsNeedPourHotDrinks(){returnGetOrDecideNextPourType()==NextPourType.Hot;}",
        "NextPourTypeGetOrDecideNextPourType(){if(_nextPourType!=NextPourType.Undecided){return_nextPourType;}"
        "if(!IsNeedPourDrinks()||!HasIceMelted()||!HasMinPourIntervalElapsed()){returnNextPourType.Undecided;}"
        "_nextPourType=((!LotteryIsColdDrinkPour())?NextPourType.Hot:NextPourType.Cold);return_nextPourType;}",
        "voidPourColdDrinks(){_drinkRemainAmount=" + str(full) + ";ApplyColdDrinkPouredState();"
        "_nextPourType=NextPourType.Undecided;}",
    ]
    if (not 0 < float(minimum) <= 86400 or not all(code.count(check) == 1 for check in checks)
            or any("_lastPourTimeSeconds=Time.time;" not in _body(code, "Apply" + kind + "DrinkPouredState")
                   for kind in ("Hot", "Cold"))):
        raise ValueError("Unsupported refill guard, fill level or cooldown")
    return float(minimum)
