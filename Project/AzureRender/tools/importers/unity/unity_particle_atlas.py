"""Pack one lifetime sequence into adjacent rigid roots with stable row selection."""
from hashlib import sha256
import math

from unity_particle_modules import _positive, _range
from unity_window_surfaces import _number


def layout(modules):
    uv = modules.get("UVModule", {})
    if uv.get("enabled") != "1":
        return None
    cycles = _number(uv["cycles"], 0, 256)
    if cycles <= .001:
        return None
    if (int(uv.get("mode", 0)) or int(uv.get("timeMode", 0)) or int(uv.get("uvChannelMask", 1)) != 1
            or any(_number(uv.get(field, 0), 0, 1) for field in ("flipU", "flipV"))):
        raise ValueError("Expected an unflipped lifetime grid on UV0")
    w, h = (_positive(uv[k], 64) for k in ("tilesX", "tilesY"))
    kind = int(uv["animationType"])
    if kind not in (0, 1) or int(uv.get("rowMode", 0)) not in (0, 1):
        raise ValueError("Unsupported particle atlas mode")
    count = w if kind else w*h
    row = _number(uv.get("rowIndex", 0), 0, h-1)
    if count > 64 or not row.is_integer():
        raise ValueError("Invalid lifetime atlas shape or row")
    frame = uv.get("frameOverTime", {"scalar": 0})
    return dict(width=w, height=h, frames=count, cycles=cycles, row=int(row),
                single=bool(kind), randomRow=int(uv.get("rowMode", 0)) == 1,
                start=_range(uv["startFrame"], 0, 1), offset=_range(frame, 0, 1))


def tiles(atlas, seed, slot):
    if not atlas:
        yield None
        return
    bits = sha256(f"tile:{seed}:{slot}".encode()).digest()
    w, h, n = (atlas[k] for k in ("width", "height", "frames"))
    def random(i):
        return int.from_bytes(bits[i:i+4], "big") / 2**32
    row = int(random(0) * h) if atlas["randomRow"] else atlas["row"]
    def pick(lo, hi, u):
        return min(n-1, math.floor(n * (lo + (hi-lo)*u)))
    start = pick(*atlas["start"], random(4)) + pick(*atlas["offset"], random(8))
    for i in range(n):
        tile = (start + i) % n
        yield tile % w, row if atlas["single"] else tile // w
