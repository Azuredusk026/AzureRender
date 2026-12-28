"""Bounded source-module translation for analytic native particle emitters."""

from hashlib import sha256
import math

from unity_mesh import position
from unity_window_surfaces import _number, _scalar


def _enabled(module):
    return module.get("enabled") == "1"


def _range(curve, lo, hi):
    mode = int(curve.get("minMaxState", 0))
    if mode not in (0, 3):
        raise ValueError("Expected a constant or two-constant particle range")
    value = _number(curve["scalar"], lo, hi)
    other = _number(curve["minScalar"], lo, hi) if mode else value
    return min(value, other), max(value, other)


def _positive(value, maximum):
    n = _number(value, 1, maximum)
    if not n.is_integer():
        raise ValueError("Expected integer particle count")
    return int(n)


def _roll(curve):
    """Return the centre and half span of a uniform circular distribution."""
    lo, hi = _range(curve, -math.tau - 1.e-5, math.tau + 1.e-5)
    span = (hi - lo) * .5
    if span > 3.142:
        # Uniform sampling over two complete revolutions has exactly the
        # same angular distribution as one. A partial extra turn does not.
        if not math.isclose(span, math.tau, abs_tol=1.e-5):
            raise ValueError("Nonuniform multi-turn particle roll")
        span = math.pi
    return .5 * (lo + hi), span


def _symmetric_tilt(initial):
    if initial.get("rotation3D") != "1":
        return 0
    x, y = (_roll(initial["startRotation" + k]) for k in "XY")
    return x[1] if x[0] == 0 and x == y else None


def _axis_sizes(initial):
    if initial.get("size3D") != "1":
        return None
    return [_range(initial[key], .0001, 10000) for key in ("startSize", "startSizeY", "startSizeZ")]


def _envelope(keys):
    if len(keys) < 2:
        return 0, 0
    attack = keys[1][0] if keys[0][1] <= 0 else 0
    release = 1 - keys[-2][0] if keys[-1][1] <= 0 else 0
    return _number(attack, 0, 1), _number(release, 0, 1)


def _shape(data, shape):
    if not _enabled(shape):
        return
    kind = int(shape["type"])
    if kind not in (0, 4, 5, 18):
        raise ValueError("Expected a sphere, cone, box or rectangular emitter")
    data["origin"] = position(shape["m_Position"])
    x, y = [math.radians(_number(shape["m_Rotation"][k], -36000, 36000)) for k in "xy"]
    data["direction"] = [math.sin(y) * math.cos(x), -math.sin(x), -math.cos(y) * math.cos(x)]
    data["spread"] = _number(shape.get("randomDirectionAmount", 0), 0, 1)
    if kind == 5:
        if abs(_number(shape["m_Rotation"].get("z", 0), -36000, 36000)) > .0001:
            raise ValueError("Rolled emitter boxes require an explicit local basis")
        data["extent"] = [_number(shape["m_Scale"][k], 0, 10000) for k in "xyz"]
    elif kind == 18:
        data["extent"] = [_number(shape["m_Scale"][k], 0, 10000) for k in "xy"] + [0]
    elif kind == 0:
        data["direction"] = [0, 0, 0]
    else:
        diameter = 2 * _number(shape["radius"]["value"], 0, 5000)
        data["extent"] = [diameter, diameter, 0]
        data["spread"] = math.sin(math.radians(_number(shape["angle"], 0, 90)))


def _modulation(data, modules, material, rule):
    size = modules.get("SizeModule", {})
    if _enabled(size):
        keys = size["curve"]["maxCurve"]["m_Curve"]
        data["grow"], data["shrink"] = _envelope([(float(k["time"]), float(k["value"])) for k in keys])
    color = modules.get("ColorModule", {})
    if _enabled(color):
        gradient = color["gradient"]["maxGradient"]
        keys = [(float(gradient["atime"+str(i)]) / 65535, float(gradient["key"+str(i)]["a"]))
                for i in range(int(gradient["m_NumAlphaKeys"]))]
        data["fadeIn"], data["fadeOut"] = _envelope(keys)
    noise = modules.get("NoiseModule", {})
    if _enabled(noise):
        data["noise"] = _number(noise["strength"]["scalar"], 0, 100)
        data["frequency"] = _number(noise["frequency"], 0, 100)
    spin = modules.get("RotationModule", {})
    if _enabled(spin):
        curve = spin["curve"]
        speed = _number(curve["scalar"], -100, 100)
        if data["billboard"]:
            speed = -speed
        knots = curve["maxCurve"]["m_Curve"]
        if not knots:
            data["spin"] = speed
        else:
            changes = sum(float(x["value"]) * float(y["value"]) < 0 for x, y in zip(knots, knots[1:]))
            cycles = max(.5, changes * .5)
            data.update(spinWave=speed * data["lifetime"] / (math.tau * cycles), spinCycles=cycles)
    velocity = modules.get("VelocityModule", {})
    if _enabled(velocity):
        data["orbit"] = -_number(velocity["orbitalY"]["scalar"], -100, 100)
        if any(int(velocity[k].get("minMaxState", 0)) == 1 for k in "xyz"):
            data["displacementClip"] = 1
        else:
            data["velocity"] = position({k: velocity[k]["scalar"] for k in "xyz"})
    limit = modules.get("ClampVelocityModule", {})
    if _enabled(limit):
        data["drag"] = -math.log1p(-_number(limit["dampen"], 0, .999)) * 60
    if "pulse" in rule:
        scale = rule["pulse"]
        if len(scale) != 3:
            raise ValueError("Expected three pulse coefficients")
        data["pulse"] = [_number(v, -.99, .99) for v in scale]
        data["pulseHz"] = abs(_scalar(material, "_Speed", -600, 600)) / math.tau
    if rule.get("bend"):
        length = _scalar(material, "_Length", 0, 100)
        frequency = _scalar(material, "_DotScale", .001, 65536)
        data["spinWave"] = data.get("spinWave", 0) + length * math.tau / frequency


def _parameters(emitter, material, rule, gravity):
    p = emitter["particle"]
    modules = p["modules"]
    initial = modules["InitialModule"]
    life, maximum = _range(initial["startLifetime"], .001, 3600)
    data = dict(origin=[0, 0, 0], lifetime=maximum, lifetimeMin=life if life != maximum else 0, speed=_number(p["simulationSpeed"], 0, 16),
                billboard=int(emitter["mode"]) in (0, 3), prewarm=p["prewarm"] == "1")
    if int(emitter["mode"]) == 3:
        data["upright"] = True
    data["speedMin"], data["speedMax"] = _range(initial["startSpeed"], 0, 1000)
    data["sizeMin"], data["sizeMax"] = _range(initial["startSize"], .0001, 10000)
    sizes = _axis_sizes(initial)
    if sizes and any(a != b for a, b in sizes):
        data["sizeMin"] = data["sizeMax"] = 1
    _, data["randomRoll"] = _roll(initial["startRotation"])
    data["tilt"] = _symmetric_tilt(initial) or 0
    strength = _number(initial["gravityModifier"]["scalar"], -100, 100)
    data["acceleration"] = [strength * v for v in gravity]
    _shape(data, modules.get("ShapeModule", {}))
    if (int(emitter["mode"]) == 4 and _enabled(modules.get("ShapeModule", {}))
            and modules["ShapeModule"].get("alignToDirection") == "1"):
        data["alignDirection"] = True
    _modulation(data, modules, material, rule)
    return data


def _frame(modules, ordinal):
    uv = modules.get("UVModule", {})
    if not _enabled(uv):
        return [1, 1, 0, 0]
    x, y = (_positive(uv[key], 64) for key in ("tilesX", "tilesY"))
    low, high = _range(uv["startFrame"], 0, 1)
    if _number(uv["cycles"], 0, 256) > .001:
        return [1, 1, 0, 0]
    first, last = min(int(x * y * low), x*y-1), min(int(x * y * high), x*y-1)
    frame = first + ordinal % (last-first+1)
    return [1/x, 1/y, (frame % x)/x, (frame // x)/y]


def _children(emitter):
    sub = emitter["particle"]["modules"].get("SubModule", {})
    if _enabled(sub):
        for item in sub["subEmitters"]:
            kind = int(item["type"])
            if kind not in (0, 2) or float(item["emitProbability"]) != 1:
                raise ValueError("Expected deterministic birth or death subemitters")
            flags = int(item.get("properties", 0))
            if kind == 0 and flags not in (0, 2):
                raise ValueError("Unsupported birth inheritance flags")
            yield item["emitter"]["fileID"], kind, flags


def _rate_schedule(curve, duration, life):
    # Integrate the normalized Hermite curve over a complete repeating
    # lifetime. Emit one timed slot for each integer crossed by the integral.
    keys = curve["maxCurve"]["m_Curve"]
    if not 2 <= len(keys) <= 128 or any(int(k.get("weightedMode", 0)) for k in keys):
        raise ValueError("Expected a bounded unweighted particle emission curve")
    if float(keys[0]["time"]) != 0 or float(keys[-1]["time"]) != 1:
        raise ValueError("Particle emission curve must span the whole cycle")
    cycles = math.ceil(life / duration)
    if cycles > 32:
        raise ValueError("Particle emission cycle exceeds the schedule budget")
    rate = _number(curve["scalar"], 0, 4096)
    emitted = total = 0
    for cycle in range(cycles):
        for left, right in zip(keys, keys[1:]):
            a, b = (_number(k["time"], 0, 1) for k in (left, right))
            if b <= a:
                raise ValueError("Particle emission keys must be strictly increasing")
            va, vb = (_number(k["value"], 0, 1) for k in (left, right))
            ma = (b-a) * _number(left["outSlope"], -1000, 1000)
            mb = (b-a) * _number(right["inSlope"], -1000, 1000)
            steps = max(4, math.ceil((b-a) * 512))
            for sample in range(steps):
                x = (sample + .5) / steps
                value = (1-x)**2 * ((1+2*x)*va + x*ma) + x*x * ((3-2*x)*vb + (x-1)*mb)
                amount = rate * duration * (b-a) * min(max(value, 0), 1) / steps
                while emitted + 1 <= total + amount:
                    emitted += 1
                    if emitted > 256:
                        raise ValueError("Particle rate curve exceeds 256 timed slots")
                    u = (sample + (emitted-total)/amount) / steps
                    yield (cycle + a + u*(b-a)) * duration, cycles * duration
                total += amount


def _emission(emitter):
    emission = emitter["particle"]["modules"]["EmissionModule"]
    if not _enabled(emission):
        raise ValueError("Expected active emission module")
    curve = emission["rateOverTime"]
    rate = curve if int(curve["minMaxState"]) == 1 else _range(curve, 0, 4096)[1]
    return rate, emission.get("m_Bursts", [])


def _count(burst):
    low, high = _range(burst["countCurve"], 1, 4096)
    if low != high:
        raise ValueError("Variable counts require a separate burst schedule")
    return _positive(high, 4096)


def _leaf_bursts(emitter, bursts, data, seed, start):
    """Flatten independent bursts onto one bounded periodic timeline."""
    source = emitter["particle"]
    duration = _number(source["lengthInSec"], .001, 3600)
    repeat = source.get("looping", "1") == "1"
    copies = math.ceil(data["lifetime"] / duration) if repeat else 1
    period = copies * duration if repeat else 0
    if copies > 32 or period > 86400:
        raise ValueError("Particle overlap exceeds the schedule budget")
    maximum = _positive(source["modules"]["InitialModule"]["maxNumParticles"], 1_000_000)
    events, candidates = [], 0
    for i, burst in enumerate(bursts):
        lo, hi = _range(burst["countCurve"], 0, 4096)
        if int(lo) != lo or int(hi) != hi:
            raise ValueError("Expected whole particles in a burst")
        probability = _number(burst.get("probability", 1), 0, 1)
        cycles = _positive(burst["cycleCount"], 4096)
        offset = _number(burst["time"], 0, duration)
        interval = _number(burst["repeatInterval"], .001, 86400)
        if offset + interval * (cycles - 1) > duration:
            raise ValueError("Particle train extends beyond its source cycle")
        candidates += cycles * copies
        if candidates > 1024:
            raise ValueError("Too many independent particle bursts")
        for turn in range(copies):
            for cycle in range(cycles):
                v = sha256(f"{seed}:{i}:{turn}:{cycle}".encode()).digest()
                if int.from_bytes(v[:4], "big") >= probability * 2**32:
                    continue
                count = int(lo) + int.from_bytes(v[4:8], "big") % (int(hi-lo) + 1)
                if count:
                    events.append((offset + cycle * interval + turn * duration, i, count))
    # A source maximum bounds allocated slots even when its bursts overlap.
    events.sort()
    remaining, i = maximum, 0
    while i < len(events) and remaining:
        when, source_index, count = events[i]
        count = min(count, remaining)
        step = float(bursts[source_index]["repeatInterval"])
        # Consecutive deterministic draws share one rigid pool and one
        # native interval. Gaps from probability tests remain gaps.
        n = 1
        while i + n < len(events) and (n+1)*count <= min(remaining, 4096):
            t, batch, amount = events[i+n]
            if batch != source_index or amount != count or abs(t - (when + n*step)) > 1.e-6:
                break
            n += 1
        yield dict(data, rate=0, delay=_number(start+when, 0, 86400), seed=seed+i,
                   period=period, cycles=n, interval=step, launches=1, count=count, scalable=count>1)
        remaining -= count*n
        i += n
    if not events:
        yield dict(data, enabled=False, rate=0, seed=seed, launches=1, cycles=1, count=1)


def _child(data, parent, copies):
    data = dict(data, rate=0, prewarm=False, cycles=parent["cycles"], interval=parent["interval"],
                launches=parent["launches"], period=parent["period"], seed=parent["seed"],
                count=copies, delay=parent["delay"] + parent["lifetime"])
    # End-of-life children share one launch center for each parent group.
    for k in ("launchRadius", "launchVelocity", "launchAcceleration", "launchSpread", "origin"):
        data[k] = parent[k]
    data["flight"] = parent.get("flight", parent["lifetime"])
    data["count"] *= parent["count"]
    return data


def schedules(renderers, materials, rules, duration, gravity, limit):
    selected = {}
    for item in renderers:
        if not item.get("enabled") or not item.get("emitter") or not item["materials"]:
            continue
        material = materials.get(item["materials"][0], {})
        rule = rules.get(material.get("name"))
        if not rule:
            continue
        if len(item["materials"]) > 1 and not (len(item["materials"]) == 2 and
                _enabled(item["particle"]["modules"].get("TrailModule", {}))):
            raise ValueError("Ambiguous particle materials")
        key = item["emitter"]
        if key in selected or rule["shader"] != material["shaderName"]:
            raise ValueError("Conflicting particle renderer or shader")
        selected[key] = (item, material, rule)
    children = {child for e, _, _ in selected.values() for child, _, _ in _children(e)}
    if not selected or children - selected.keys():
        raise ValueError("Missing particle renderer or subemitter binding")
    visited = set()

    def expand(key, data, ordinal, path):
        if key in path or len(path) > 2:
            raise ValueError("Cyclic or overly deep particle subemitter graph")
        visited.add(key)
        e, material, rule = selected[key]
        if data["rate"] > 0:
            per_source = min(_positive(e["particle"]["modules"]["InitialModule"]["maxNumParticles"], 1_000_000),
                             math.ceil(data["lifetime"] * data["rate"]))
            slots = per_source * data.get("sourceSlots", 1)
        else:
            data["count"] = min(data["count"], limit)
            slots = data["cycles"] * data["launches"] * data["count"]
        if slots > 4096:
            raise ValueError("Particle group exceeds the native palette budget")
        yield e, material, rule, data, slots, _frame(e["particle"]["modules"], ordinal)
        for child, kind, flags in _children(e):
            c, mat, profile = selected[child]
            rate, bursts = _emission(c)
            if kind == 0:
                if (path or data["rate"] <= 0 or "displacementClip" in data or not rate or isinstance(rate, dict)
                        or bursts or not int(c["particle"].get("looping", 1)) or list(_children(c))):
                    raise ValueError("Birth event requires two continuous emitters")
                sub = _parameters(c, mat, profile, gravity)
                if sub["speed"] <= 0:
                    raise ValueError("Birth emitter requires a positive clock rate")
                sub.update(rate=rate, seed=int(sha256(child.encode()).hexdigest()[:7], 16),
                           delay=_range(c["particle"]["startDelay"], 0, 86400)[0], prewarm=False,
                           birthSource=key, sourceSlots=slots, inheritSize=flags == 2)
                yield from expand(child, sub, ordinal, path | {key})
                continue
            if rate or len(bursts) != 1 or float(bursts[0]["time"]) != 0:
                raise ValueError("Expected a single subemitter burst on parent death")
            sub = _child(_parameters(c, mat, profile, gravity), data, _count(bursts[0]))
            yield from expand(child, sub, ordinal, path | {key})

    for key, (e, mat, rule) in selected.items():
        if key in children:
            continue
        rate, bursts = _emission(e)
        if rate and bursts:
            raise ValueError("Mixed burst and continuous rate require separate emitters")
        data = _parameters(e, mat, rule, gravity)
        seed = int(sha256(key.encode()).hexdigest()[:7], 16)
        start = _range(e["particle"]["startDelay"], 0, 86400)[0]
        if isinstance(rate, dict):
            period = _number(e["particle"]["lengthInSec"], .001, 3600)
            for ordinal, (delay, cycle) in enumerate(_rate_schedule(rate, period, data["lifetime"])):
                slot = dict(data, delay=start+delay, seed=seed+ordinal, rate=0, period=cycle, cycles=1,
                            count=1, launches=1, interval=1., scalable=True)
                yield from expand(key, slot, ordinal, set())
        elif rate:
            yield from expand(key, dict(data, delay=start, seed=seed, rate=rate), 0, set())
        elif not bursts:
            visited.add(key)
        if bursts and not list(_children(e)) and any(
                data["lifetime"] > float(e["particle"]["lengthInSec"]) or
                int(burst["countCurve"].get("minMaxState", 0)) != 0 or
                float(burst.get("probability", 1)) != 1 for burst in bursts):
            for index, wave in enumerate(_leaf_bursts(e, bursts, data, seed, start)):
                yield from expand(key, wave, index, set())
            continue
        for index, burst in enumerate(bursts):
            cycles = _positive(burst["cycleCount"], 4096)
            train = dict(data, rate=0, delay=start + _number(burst["time"], 0, duration),
                         seed=seed+index, period=duration, interval=_number(burst["repeatInterval"], .001, 86400),
                         cycles=cycles, launches=_count(burst), count=1, scalable=False)
            mean = (train["speedMin"] + train["speedMax"]) / 2
            delta = (train["speedMax"] - train["speedMin"]) / 2
            cone = mean * train.get("spread", 0)
            axis = train.get("direction", [0, 0, -1])
            train.update(launchVelocity=[mean*v for v in axis],
                         launchSpread=[delta*abs(v) + cone*(1-abs(v)) for v in axis],
                         launchAcceleration=train["acceleration"], acceleration=[0, 0, 0],
                         launchRadius=train.pop("extent", [0])[0] / 2, speedMin=0, speedMax=0)
            yield from expand(key, train, index, set())
    if visited != selected.keys():
        raise ValueError("Unreachable particle emitter cycle")
