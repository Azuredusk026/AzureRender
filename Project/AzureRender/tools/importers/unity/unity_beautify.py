"""Compile active Beautify Volume overrides in Unity priority order."""
import math

import numpy as np

from unity_project_settings import linear_project
from unity_source import local


# Scalar domains come from the target post-processing controls. A serialized
# slider on an inactive effect is retained by the source record, never applied.
_SLIDERS = {
    "bloomIntensity": ("bloomStrength", 0, 2),
    "bloomThreshold": ("bloomThreshold", .75, 8),
    "bloomSpread": ("bloomScatter", .5, 1),
    "saturate": ("vibrance", 0, 3),
    "contrast": ("contrast", 1, 2),
}
# Serialized Beautify component defaults. Missing overrides inherit the stack.
_RINGS = {"vignettingOuterRing": 0, "vignettingInnerRing": 0, "vignettingFade": 0,
          "vignettingBlink": 0, "vignettingAspectRatio": 1}
_VECTORS = {"vignettingCenter": {"x": .5, "y": .5}, "vignettingColor": {"r": 0, "g": 0, "b": 0, "a": 1}}
_OPERATORS = ("Linear", "ACESFitted", "ACES", "AGX")
_OTHER_BLOOM_PASSES = ("bloomCustomize", "bloomQuickerBlur", "bloomAntiflicker",
                       "bloomConservativeThreshold", "bloomExcludeLayers", "downsampling")


def _number(key, raw, high, low=0):
    try:
        number = float(raw)
    except (TypeError, ValueError) as exc:
        raise ValueError(f"Invalid Beautify {key}") from exc
    if not math.isfinite(number) or not low <= number <= high:
        raise ValueError(f"Beautify {key} outside [{low}, {high}]")
    return number


class BeautifyStack:
    """Blend linear multipliers before converting to EV. Keep URP exposure independent."""

    def __init__(self):
        self.values = {}
        self.owners = {}
        self.pyramid_controls = False
        self.weight_slots = 0

    def push(self, effect, values, weight):
        self._push_vignette(effect, values, weight)
        self._push_pyramid(effect, values, weight)
        if "tintColor" in values:
            color = values["tintColor"]
            if not isinstance(color, dict) or not set("rgba") <= color.keys():
                raise ValueError("Invalid Beautify tintColor")
            for channel in "rgba":
                self._blend("tintColor." + channel, _number("tintColor", color[channel], 1),
                            0. if channel == "a" else 1., weight)
        for key in ("disabled", "turboMode", "vignettingCircularShape", *_OTHER_BLOOM_PASSES):
            if key in values:
                if str(values[key]) not in ("0", "1"):
                    raise ValueError(f"Invalid Beautify {key} override")
                self.values[key] = str(values[key]) == "1"
                self.owners[key] = effect
        if "tonemap" in values:
            operator = _number("tonemap", values["tonemap"], len(_OPERATORS)-1)
            if not operator.is_integer():
                raise ValueError("Invalid Beautify tonemap operator")
            self.values["tonemap"] = _OPERATORS[int(operator)]
            self.owners["tonemap"] = effect
        for key, (_, default, maximum) in _SLIDERS.items():
            if key in values:
                minimum = -2 if key == "saturate" else 0
                self._blend(key, _number(key, values[key], maximum, minimum), default, weight)
                self.owners[key] = effect
        for key in ("brightness", "tonemapExposurePre", "tonemapBrightnessPost"):
            if key in values:
                self._blend(key, _number(key, values[key], 256, 1 / 256), 1, weight)
                self.owners[key] = effect

    def _blend(self, key, value, default, weight):
        previous = self.values.get(key, default)
        self.values[key] = value if weight == 1 else previous + (value - previous) * weight

    def _push_pyramid(self, effect, values, weight):
        # Older profiles can expose weights without the renderer's layout controls.
        self.pyramid_controls |= "turboMode" in effect.data or "bloomResolution" in effect.data
        count = 0
        while count < 6 and f"bloomWeight{count}" in effect.data:
            count += 1
        self.weight_slots = max(self.weight_slots, count)
        if "bloomResolution" in values:
            value = _number("bloomResolution", values["bloomResolution"], 10, 1)
            if not value.is_integer():
                raise ValueError("Expected integer Beautify bloomResolution")
            # Unity IntParameter.Interp truncates after each float32 interpolation.
            start = np.float32(self.values.get("bloomResolution", 1))
            self.values["bloomResolution"] = int(start + (np.float32(value) - start) * np.float32(weight))

    def pyramid(self, project):
        v = self.values
        if v.get("disabled") or not v.get("bloomIntensity"):
            return {}
        if not self.pyramid_controls:
            return {"render.bloomPyramidLevels": self.weight_slots, "render.bloomWide": True} if self.weight_slots else {}
        # The renderer iterates over the highest mip index inclusively.
        turbo = v.get("turboMode", False)
        levels = 4 if turbo else 6
        unsupported = next((key for key in _OTHER_BLOOM_PASSES if v.get(key)), None)
        if unsupported:
            project.warning(self.owners[unsupported], unsupported, "unsupported-bloom-pass-using-normalized-filter")
            return {"render.bloomPyramidLevels": levels, "render.bloomWide": True}
        return {"render.bloomPyramidLevels": levels, "render.bloomReconstruction": 2 if turbo else 1,
                "render.bloomResolution": v.get("bloomResolution", 1)}

    def scene_tint(self, project):
        """Resolve Material.SetColor and the shader's alpha-weighted RGB multiplier."""
        alpha = self.values.get("tintColor.a", 0.)
        if not alpha:
            return [1.] * 3
        rgb = [self.values["tintColor." + key] for key in "rgb"]
        if linear_project(project):
            rgb = [x / 12.92 if x <= .04045 else ((x + .055) / 1.055) ** 2.4 for x in rgb]
        return [1 + (x - 1) * alpha for x in rgb]

    def _push_vignette(self, effect, values, weight):
        for key, default in _RINGS.items():
            if key in values:
                low = -2 if key == "vignettingOuterRing" else 0
                self._blend(key, _number(key, values[key], 1, low), default, weight)
                self.owners[key] = effect
        for key, channels in _VECTORS.items():
            if key not in values:
                continue
            vector = values[key]
            if not isinstance(vector, dict):
                raise ValueError(f"Invalid Beautify {key}")
            for channel, default in channels.items():
                if channel in vector:
                    value = _number(key, vector[channel], 1) if channel == "a" else float(vector[channel])
                    if not math.isfinite(value):
                        raise ValueError(f"Invalid Beautify {key}")
                    self._blend(key + "." + channel, value, default, weight)
        if "vignettingMask" in values:
            self.values["vignettingMask"] = local(values["vignettingMask"]) != "0"

    def _vignette(self, compiler, settings):
        v = self.values
        active = next((k for k in _RINGS if k != "vignettingAspectRatio" and v.get(k, 0) > 0), None)
        if not active:
            return
        # Beautify stores squared distances in UV space. The native falloff
        # uses a smoothstep in twice the radial distance, with the same endpoints.
        outer = 1 - v.get("vignettingOuterRing", 0)
        inner = max(0, min(1 - v.get("vignettingInnerRing", 0), outer - .0001))
        incompatible = (v.get("vignettingAspectRatio", 1) != 1 or v.get("vignettingCircularShape")
                        or v.get("vignettingMask") or v.get("vignettingBlink") or v.get("vignettingFade")
                        or any(v.get("vignettingCenter." + axis, .5) != .5 for axis in "xy")
                        or any(v.get("vignettingColor." + channel, 0) != 0 for channel in "rgb")
                        or settings.get("vignetteStrength", 0) > 0 or not .05 <= 2 * math.sqrt(outer) <= 3)
        if incompatible:
            compiler.project.warning(self.owners[active], active, "unsupported-vignette-shape-or-stack")
            return
        settings.update(vignetteInner=2 * math.sqrt(inner), vignetteOuter=2 * math.sqrt(outer),
                        vignetteStrength=v.get("vignettingColor.a", 1))

    def apply(self, compiler, settings):
        values = self.values
        if not values or values.get("disabled"):
            return
        self._vignette(compiler, settings)
        linear = linear_project(compiler.project)
        for key, (target, default, maximum) in _SLIDERS.items():
            # An enabled bloom pass also samples the component defaults for
            # controls with no active override in the entire Volume stack.
            required = values.get("bloomIntensity", 0) > 0 and key in ("bloomThreshold", "bloomSpread")
            if key not in values and not required:
                continue
            value = values.get(key, default)
            if key == "contrast" and linear:
                value = 1 + (value - 1) / 2.2
            elif key == "bloomThreshold" and linear:
                value *= value
            elif key == "bloomIntensity" and values.get("turboMode"):
                value *= 2
            elif key == "bloomSpread":
                value = .05 + .9 * value
            if value > maximum:
                compiler.project.warning(self.owners[key], key, "converted-value-exceeds-native-range")
            settings[target] = min(value, maximum)
        if "bloomIntensity" in values:
            settings["bloomEnabled"] = values["bloomIntensity"] > 0
        scale = values.get("brightness", 1)
        mode = values.get("tonemap", "Linear")
        if mode in ("ACESFitted", "AGX"):
            compiler.project.warning(self.owners["tonemap"], "tonemap", "unsupported-curve-" + mode)
        elif mode == "ACES":
            settings.update(toneMapping=True, toneCurve="aces")
            scale *= values.get("tonemapExposurePre", 1)
            if values.get("tonemapBrightnessPost", 1) != 1:
                compiler.project.warning(self.owners["tonemapBrightnessPost"], "tonemapBrightnessPost",
                                         "post-curve-multiplier-not-supported")
        elif "tonemap" in values:
            settings.update(toneMapping=False)
            settings.pop("toneCurve", None)
        if "brightness" in values or mode == "ACES":
            exposure = settings.get("exposure", 0) + math.log2(scale)
            if not -8 <= exposure <= 8:
                raise ValueError("Combined Beautify brightness exceeds the native exposure range")
            settings["exposure"] = exposure


def bloom_settings(project, stacks):
    """The native pyramid is shared by all scenarios that actually enable bloom."""
    if not stacks:
        return {}
    requests = [stack.pyramid(project) for stack in stacks]
    if all(item == requests[0] for item in requests):
        return requests[0]
    owner = next(s.owners["bloomIntensity"] for s, item in zip(stacks, requests) if item)
    project.warning(owner, "bloomResolution", "incompatible-bloom-pyramids-using-normalized-filter")
    levels = max(item.get("render.bloomPyramidLevels", 0) for item in requests)
    return {"render.bloomPyramidLevels": levels, "render.bloomWide": True}
