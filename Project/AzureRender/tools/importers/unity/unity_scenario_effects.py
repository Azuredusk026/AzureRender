"""Publish Unity stage materials and an optional Euler camera clip to native services."""

from hashlib import sha256
import math
import struct

from unity_mesh import euler
from unity_source import component
from unity_window_surfaces import _number, _scalar


# The screen passes declare their texture extents and filtering in AzureRenderFrame.
_IMAGES = {
    "blackout": {"ramp": (32, 32), "timeline": (64, 1)},
    "noise": {"instabilityTimeline": (64, 1)},
    "chromatic": {"noise": (256, 256), "timeline": (64, 1)},
    "glitch": {"timeline": (64, 1)},
    "move": {"bands": (1, 32), "instability": (64, 1), "flow": (32, 18), "timeline": (32, 1)},
}
_FIELDS = {
    "blackout": {"length": (0, 1), "dotScale": (1, 128), "speed": (0, 128),
                 "blindTop": (0, 128), "blindBottom": (0, 128)},
    "chromatic": {"filamentScale": (1, 128), "rage": (0, 1)},
    "glitch": {"length": (-1, 1), "dotScale": (1, 128), "speed": (0, 128)},
    "move": {"speed": (0, 128)},
    "noise": {},
}


def _source(project, path, kind):
    loc = (project.root / path).resolve(strict=True)
    if not loc.is_relative_to(project.assets.resolve()) or loc.stat().st_size > 4 << 20:
        raise ValueError("Stage material or camera clip must be a local Unity asset")
    found = [o.data for o in project.objects(loc).values() if o.kind == kind]
    if len(found) != 1:
        raise ValueError("Expected one " + kind)
    return found[0]


def _orientation(angles):
    # Unity applies Euler angles Z, X, Y. Reflect the quaternion across Z
    # before applying the same conversion as a static camera.
    a, b, c = [math.radians(v) * .5 for v in angles]
    sx, sy, sz = map(math.sin, (a, b, c))
    cx, cy, cz = map(math.cos, (a, b, c))
    return euler((-(cy*sx*cz+sy*cx*sz), -(sy*cx*cz-cy*sx*sz), cy*cx*sz-sy*sx*cz, cy*cx*cz+sy*sx*sz))


def _camera(project, options):
    clip = _source(project, options["clip"], "AnimationClip")
    curves = [r for r in clip["m_EulerCurves"] if r["path"] == options["binding"]]
    if len(curves) != 1 or not isinstance(options["node"], str) or not options["node"]:
        raise ValueError("Expected one camera rotation binding")
    keys = curves[0]["curve"]["m_Curve"]
    if not 2 <= len(keys) <= 512 or any(int(k.get("weightedMode", 0)) for k in keys):
        raise ValueError("Expected unweighted camera curves")
    times = [_number(k["time"], 0, 60) for k in keys]
    if times[0] != 0 or any(a >= b for a, b in zip(times, times[1:])):
        raise ValueError("Expected increasing camera times starting at zero")
    duration = times[-1]
    frames = math.ceil(duration * 60)
    result, at = [], 0
    for index in range(frames + 1):
        t = duration * index / frames
        while at+2 < len(times) and t >= times[at+1]:
            at += 1
        width = times[at+1]-times[at]
        x = min(1., max(0., (t-times[at])/width))
        lo, hi = keys[at:at+2]
        v = []
        for axis in "xyz":
            a, b = (_number(key["value"][axis], -36000, 36000) for key in (lo, hi))
            l, r = float(lo["outSlope"][axis]), float(hi["inSlope"][axis])
            if math.isnan(l) or math.isnan(r):
                raise ValueError("Invalid camera tangent")
            if math.isinf(l) or math.isinf(r):
                v.append(a if x < 1 else b)
            else:
                amount = x*x*(3-2*x)
                v.append(_number(a+(b-a)*amount+x*(1-x)*width*((1-x)*l-x*r), -36000, 36000))
        pose = _orientation(v)
        if result:
            pose = [p+(q-p+180) % 360-180 for p, q in zip(result[-1], pose)]
        result.append([round(k, 6) for k in pose])
    return {"duration": duration, "samples": result, "node": options["node"]}


def _layer(project, kind, path, files):
    source = {"properties": _source(project, path, "Material")["m_SavedProperties"]}
    by_size = {}
    for row in source["properties"]["m_TexEnvs"]:
        for key, link in row.items():
            ref = link["m_Texture"]
            if not ref.get("guid") or key == "_RenderTexture":
                continue
            tex = project.resolve(ref)
            if (tex.suffix.lower() != ".png" or not tex.resolve().is_relative_to(project.assets.resolve())
                    or tex.stat().st_size > 4 << 20):
                raise ValueError("Expected a bounded stage PNG")
            raw = project.read(tex)
            if len(raw) < 33 or not raw.startswith(b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR"):
                raise ValueError("Invalid screen texture")
            dims = struct.unpack(">II", raw[16:24])
            if dims not in _IMAGES[kind].values():
                raise ValueError("Unexpected screen texture dimensions")
            name = "screen-" + sha256(raw).hexdigest()[:24] + ".png"
            if by_size.setdefault(dims, name) != name:
                raise ValueError("Ambiguous screen texture binding")
            files[name] = raw
    if set(by_size) != set(_IMAGES[kind].values()):
        raise ValueError("Missing " + kind + " texture")
    data = {key: "assets:/" + by_size[dims] for key, dims in _IMAGES[kind].items()}
    for key, (low, high) in _FIELDS[kind].items():
        data[key] = _scalar(source, "_" + key[0].upper()+key[1:], low, high)
    if _scalar(source, "_Ratio", 0, 1) != 0 or _scalar(source, "_Unstable", 0, 1) != 0:
        raise ValueError("Story effects must begin inactive")
    data["opacity" if kind == "noise" else "ratio"] = 0
    if kind == "blackout":
        data["blind"] = False
    if kind == "glitch":
        data["cameraActive"] = False
    return data


def _opening_blur(options, plan, components):
    projection = options.get("directions", {}).get("projection", {})
    volume = projection.get("opening", {}).get("volume")
    if volume is None:
        return
    keys = volume["keys"]
    duration = _number(volume["duration"], 1.e-6, 600)
    if "camera" not in plan or not 2 <= len(keys) <= 512:
        raise ValueError("Scene blur requires a camera and a bounded weight track")
    samples = []
    for key in keys:
        time = _number(key["time"], 0, duration)
        if samples and time <= samples[-1]["time"]:
            raise ValueError("Expected increasing blur times")
        if not all(isinstance(key[k], bool) for k in ("step", "holdPrevious")):
            raise ValueError("Expected boolean blur step flags")
        samples.append(dict(time=time, value=_number(key["value"], 0, 1),
                            incoming=_number(key["incoming"], -1.e6, 1.e6),
                            outgoing=_number(key["outgoing"], -1.e6, 1.e6),
                            step=key["step"], holdPrevious=key["holdPrevious"]))
    plan["camera"]["blur"] = dict(duration=duration, keys=samples)
    radius = min(12., _number(volume["blurIntensity"], 0, 256))
    name = "azure.screen-blur"
    components[name] = component(name, dict(radius=radius, weight=0.))


def scenario_effect_options(project, output, options):
    spec = options.get("story", {}).get("screenEffects")
    if spec is None:
        return options
    if not isinstance(spec, dict) or set(spec) - {"materials", "voice", "camera", "sharing", "glitchCamera"}:
        raise ValueError("Unknown story screen effect option")
    channel = options.get("mixerGraph", {}).get("channels", {}).get("voice")
    if not channel or "shelves" not in options["story"] or set(spec.get("materials", {})) != set(_IMAGES):
        raise ValueError("Story effects require the dialogue reader, voice channel and all screen materials")
    voice = spec["voice"]
    plan = {"voice": {"node": channel, "pitch": _number(voice["pitch"], .25, 4),
                      "highPassHz": _number(voice["highPassHz"], 0, 20000),
                      "lowPassHz": _number(voice["lowPassHz"], 1, 20000)}}
    if plan["voice"]["highPassHz"] >= plan["voice"]["lowPassHz"]:
        raise ValueError("The voice passband must be non-empty")
    if "camera" in spec:
        plan["camera"] = _camera(project, spec["camera"])
    if "sharing" in spec:
        plan["sharing"] = spec["sharing"]
    files, components = {}, {}
    _opening_blur(options, plan, components)
    for key, path in spec["materials"].items():
        model = _layer(project, key, path, files)
        if key == "glitch" and "glitchCamera" in spec:
            for field, lo, hi in (("fieldOfView", 1, 179), ("nearPlane", .001, 100), ("farPlane", 1, 10000)):
                model[field] = _number(spec["glitchCamera"][field], lo, hi)
            if model["farPlane"] <= model["nearPlane"]:
                raise ValueError("Invalid secondary camera clipping planes")
        name = "azure.screen-" + key
        components[name] = component(name, model)
    name = "azure.screen-frame-hold"
    components[name] = component(name, {"active": False})
    created = []
    try:
        for name, payload in files.items():
            target = output / name
            if target.is_symlink() or (target.exists() and target.read_bytes() != payload):
                raise ValueError("Screen texture path occupied")
            if not target.exists():
                with target.open("xb") as stream:
                    created.append(target)
                    stream.write(payload)
    except Exception:
        for target in created:
            target.unlink(missing_ok=True)
        raise
    return dict(options, storyEffects={"plan": plan, "components": components})
