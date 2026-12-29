"""Evaluate a serialized Unity atmosphere profile at the runtime sample time."""
from __future__ import annotations

from colorsys import hsv_to_rgb, rgb_to_hsv
from math import isfinite

from unity_animation import interpolate, keys


_AMBIENT = ("ambientLightZenithColor", "ambientLightHorizonColor")
_FOG = tuple(f"fogColor{i}" for i in range(1, 6))
_COLORS = (*_AMBIENT, "skyZenithColor", "skyHorizonColor", "starColor",
           "cloudColor", "cloudHighlightColor", "highAltitudeCloudColor", "lightScatteringColor",
           "galaxy1Color", "galaxy2Color", "galaxy3Color", *_FOG, "fogFlareColor", "fogMoonFlareColor")
_SCALARS = ("ambientLightMultiplier", "galaxyIntensity", "cloudSunHighlightFalloff",
            "cloudCohesion", "sunDirection", "sunPitch", "gradientExponent", "cloudMainScale",
            "cloudDetailScale", "cloudDetailAmount", "cloudThickness", "acScale", "fogSmoothness",
            "fogDensityMultiplier", "fogVariationAmount", "fogVariationScale", "fogVariationDistance",
            "fogHeight", "fogLightFlareIntensity", "fogLightFlareFalloff", "fogLightFlareSquish")


def _number(value):
    result = float(value)
    if not isfinite(result):
        raise ValueError("Non-finite atmosphere profile value")
    return result


def _color(value):
    rgb = {k: _number(value[k]) for k in "rgb"}
    if min(rgb.values()) < 0:
        raise ValueError("Negative atmosphere color channel")
    return rgb


def _alpha(key):
    value = _number(key["a"])
    if not 0 <= value <= 1:
        raise ValueError("Invalid atmosphere alpha")
    return {"a": value}


def _gradient(data, day, *, alpha=False):
    # Each serialized key packs two tracks with independent counts and times.
    count = int(data["m_NumAlphaKeys" if alpha else "m_NumColorKeys"])
    if not 1 <= count <= 8 or int(data.get("m_Mode", 0)):
        raise ValueError("Expected a Unity blend gradient with 1 to 8 color keys")
    prefix, decode = ("atime", _alpha) if alpha else ("ctime", _color)
    stops = [(int(data[f"{prefix}{i}"]), decode(data[f"key{i}"])) for i in range(count)]
    if stops[0][0] < 0 or stops[-1][0] > 65535 or any(a[0] >= b[0] for a, b in zip(stops, stops[1:])):
        raise ValueError("Unity gradient keys must be increasing uint16 times")
    t = day * 65535
    if t <= stops[0][0]:
        return stops[0][1]
    for (start, left), (end, right) in zip(stops, stops[1:]):
        if t <= end:
            weight = (t - start) / (end - start)
            return {k: left[k] + (right[k] - left[k]) * weight for k in left}
    return stops[-1][1]


def _filter(value, overrides):
    h, s, v = rgb_to_hsv(*(value[k] for k in "rgb"))
    s = max(0., min(10., s + _number(overrides.get("filterSaturation", 0))))
    v = max(0., min(10., v + _number(overrides.get("filterValue", 0))))
    factor = _color(overrides["filterColor"]) if "filterColor" in overrides else {}
    return {k: channel * factor.get(k, 1.) for k, channel in zip("rgb", hsv_to_rgb(h, s, v), strict=True)}


def sample_profile(data, day, effects=()):
    """Sample base properties, then apply the selected weather's ambient filter once."""
    day = _number(day)
    if not 0. <= day <= 1.:
        raise ValueError("Unity atmosphere time must be in [0, 1]")
    overrides = {k: v for fx in effects for k, v in fx["overrides"].items()}
    result = {}
    for i in range(1, 5):
        name = f"fogStart{i}"
        if name in data:
            result[name] = _number(data[name]["value"])
    for name in (*_COLORS, *_SCALARS):
        if name not in data:
            continue
        prop = data[name]
        mode = int(prop["mode"])
        if mode not in (0, 1):
            raise ValueError("Unsupported atmosphere property mode for " + name)
        if name in _COLORS:
            value = _color(prop["colorVal"]) if mode else _gradient(prop["gradientVal"], day)
            if name in _FOG:
                value.update(_alpha(prop["colorVal"]) if mode else _gradient(prop["gradientVal"], day, alpha=True))
            if name in _AMBIENT and overrides.keys() & {"filterSaturation", "filterValue", "filterColor"}:
                value = _filter(value, overrides)
        else:
            value = _number(prop["floatVal"] if mode else interpolate(keys(prop["curveVal"], 1), day)[1])
        result[name] = value
    return result
