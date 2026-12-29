"""Evaluate a serialized Unity atmosphere profile at the runtime sample time."""
from __future__ import annotations

from colorsys import hsv_to_rgb, rgb_to_hsv
from math import isfinite

from unity_animation import interpolate, keys


_AMBIENT = ("ambientLightZenithColor", "ambientLightHorizonColor")
_COLORS = (*_AMBIENT, "skyZenithColor", "skyHorizonColor", "starColor",
           "cloudColor", "cloudHighlightColor", "highAltitudeCloudColor")
_SCALARS = ("ambientLightMultiplier", "galaxyIntensity", "cloudSunHighlightFalloff",
            "cloudCohesion", "sunDirection", "sunPitch")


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


def _gradient(data, day):
    # Color and alpha keys use independent times. Only the RGB radiance is consumed.
    count = int(data["m_NumColorKeys"])
    if not 1 <= count <= 8 or int(data.get("m_Mode", 0)):
        raise ValueError("Expected a Unity blend gradient with 1 to 8 color keys")
    stops = [(int(data[f"ctime{i}"]), _color(data[f"key{i}"])) for i in range(count)]
    if stops[0][0] < 0 or stops[-1][0] > 65535 or any(a[0] >= b[0] for a, b in zip(stops, stops[1:])):
        raise ValueError("Unity gradient color keys must be increasing uint16 times")
    t = day * 65535
    if t <= stops[0][0]:
        return stops[0][1]
    for (start, left), (end, right) in zip(stops, stops[1:]):
        if t <= end:
            weight = (t - start) / (end - start)
            return {k: left[k] + (right[k] - left[k]) * weight for k in "rgb"}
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
    for name in (*_COLORS, *_SCALARS):
        if name not in data:
            continue
        prop = data[name]
        mode = int(prop["mode"])
        if mode not in (0, 1):
            raise ValueError("Unsupported atmosphere property mode for " + name)
        if name in _COLORS:
            value = _color(prop["colorVal"]) if mode else _gradient(prop["gradientVal"], day)
            if name in _AMBIENT and overrides.keys() & {"filterSaturation", "filterValue", "filterColor"}:
                value = _filter(value, overrides)
        else:
            value = _number(prop["floatVal"] if mode else interpolate(keys(prop["curveVal"], 1), day)[1])
        result[name] = value
    return result
