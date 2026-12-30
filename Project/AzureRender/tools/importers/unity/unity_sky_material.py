"""Map Unity's desktop atmosphere controls to the native sky material contract."""
from math import isfinite


# (serialized property, component count, native minimum, native maximum).
# Bounds mirror SkyMaterial.hpp. They reject invalid inputs without recoloring them.
_DOME = {
    "domeRadius": (None, 1, 0, 2), "domeCenter": (None, 2, 0, 1),
    "domeRotationDegrees": (None, 1, -360, 360),
}
_FIELDS = {
    "sky": {
        **_DOME,
        "starTiling": ("starTiling", 1, .01, 64), "galaxyTiling": ("galaxyTiling", 3, .01, 64),
        "filter": ("filterColor", 3, 0, 16), "stars": ("starColor", 3, 0, 256),
        "scatter": ("lightScatteringColor", 3, 0, 64),
        **{name: (f"galaxy{i}Color", 3, 0, 64)
           for i, name in enumerate(("galaxyLow", "galaxyMid", "galaxyHigh"), 1)},
        "saturation": ("filterSaturation", 1, 0, 4), "value": ("filterValue", 1, -1, 4),
        "exponent": ("gradientExponent", 1, .01, 32), "galaxyIntensity": ("galaxyIntensity", 1, 0, 64),
    },
    "clouds": {
        **_DOME, "cutoff": (None, 1, 0, 1),
        "filter": ("cloudFilter", 3, 0, 16), "sunFilter": ("sunFilter", 3, 0, 16),
        "coverage": ("cumulus", 1, 0, 4), "mainScale": ("cloudMainScale", 1, .01, 256),
        "detailScale": ("cloudDetailScale", 1, .01, 256), "detailAmount": ("cloudDetailAmount", 1, 0, 100),
        "cohesion": ("cloudCohesion", 1, 0, 1), "thickness": ("cloudThickness", 1, .01, 64),
        **{name: (name, 1, 0, 4) for name in ("cirrus", "altocumulus", "cirrostratus", "chemtrails")},
        "altoScale": ("acScale", 1, .01, 256),
    },
    "fog": {
        "flareColor": ("fogFlareColor", 3, 0, 256), "oppositeFlareColor": ("fogMoonFlareColor", 3, 0, 256),
        "flareIntensity": ("fogLightFlareIntensity", 1, 0, 16), "flareFalloff": ("fogLightFlareFalloff", 1, .01, 512),
        "flareSquish": ("fogLightFlareSquish", 1, .01, 64),
        **{f"color{i}": (f"fogColor{i}", 4, 0, 64) for i in range(1, 6)},
        "distances": ("fogStarts", 4, .001, 1e6), "density": (None, 1, 0, 16),
        "intensity": (None, 1, 0, 64), "height": ("fogHeight", 1, .001, 2),
        "smoothness": ("fogSmoothness", 1, 0, 1), "variationAmount": ("fogVariationAmount", 1, 0, 1),
        "variationScale": ("fogVariationScale", 1, .001, 1024),
        "variationDistance": ("fogVariationDistance", 1, .001, 1e6),
    },
}


def checked_material(patch):
    """Validate a sparse lighting patch. Images belong only to the level."""
    if not isinstance(patch, dict) or patch.keys() - _FIELDS.keys():
        raise ValueError("Unknown sky material group")
    result = {}
    for group, data in patch.items():
        if not isinstance(data, dict) or data.keys() - _FIELDS[group].keys():
            raise ValueError("Unknown sky material property in " + group)
        row = result[group] = {}
        for key, raw in data.items():
            _, count, lo, hi = _FIELDS[group][key]
            values = [raw] if count == 1 else raw
            if (not isinstance(values, list) or len(values) != count or
                    any(type(v) not in (int, float) or not lo <= v <= hi or not isfinite(v) for v in values)):
                raise ValueError(f"Invalid sky material {group}.{key}")
            if key == "distances" and any(a >= b for a, b in zip(values, values[1:])):
                raise ValueError("Sky fog distances must increase")
            if key.startswith("color") and values[3] > 1:
                raise ValueError("Sky fog alpha exceeds one")
            row[key] = float(raw) if count == 1 else list(map(float, raw))
    return result


def apply_material(sky, atmosphere, weather, effects, audit):
    """The weather module and then individual enabled effects override the sampled atmosphere."""
    values = {**atmosphere, **weather}
    for effect in effects:
        values.update(effect["overrides"])
    # The source interpolates horizon -> zenith with 1 - pow(radius², power).
    # A zero power is a constant horizon. Preserve both inputs for re-export.
    if "gradientExponent" in values and float(values["gradientExponent"]) == 0:
        audit["constantGradient"] = {"exponent": 0, "horizon": list(sky["horizonColor"]),
                                     "zenith": list(sky["zenithColor"])}
        sky["zenithColor"] = list(sky["horizonColor"])
        del values["gradientExponent"]
    for kind in ("cumulus", "cirrus", "altocumulus", "cirrostratus", "chemtrails"):
        if kind + "Coverage" in values:
            values[kind] = values[kind + "Coverage"]
    starts = [float(values[f"fogStart{i}"]) for i in range(1, 5) if f"fogStart{i}" in values]
    if starts:
        values["fogStarts"] = starts
    patch = {}
    for group, fields in _FIELDS.items():
        for name, (prop, channels, _, _) in fields.items():
            if prop is None or prop not in values:
                continue
            raw = values[prop]
            if channels == 1:
                # Source saturation is an offset. The native multiplier is neutral at one.
                value = float(raw) + (1 if name == "saturation" else 0)
            elif prop == "galaxyTiling":
                value = [float(raw[k]) for k in "xyz"]
            elif prop == "fogStarts":
                value = raw
            else:
                value = [float(raw[k]) for k in "rgba"[:channels]]
            patch.setdefault(group, {})[name] = value
    if "fogComposition" in audit:
        patch.setdefault("fog", {}).update({k: audit["fogComposition"][k] for k in ("density", "intensity")})
    for group, name in (("sky", "skyMesh"), ("clouds", "cloudMesh")):
        layer = audit["skyLayers"].get(name, {})
        if "dome" in layer:
            patch.setdefault(group, {}).update(layer["dome"]["parameters"])
        if "program" in layer:
            patch.setdefault(group, {}).update(layer["program"]["parameters"])
        if group == "clouds" and "cutoff" in layer:
            patch.setdefault(group, {})["cutoff"] = layer["cutoff"]
    sky["material"] = checked_material(patch)
    if patch.get("clouds", {}).get("coverage", 0) > 0 and "cloudTexture" not in audit["skyImages"]:
        raise ValueError("Positive cloud coverage needs a cloudTexture")
