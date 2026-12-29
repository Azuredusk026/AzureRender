"""Compile active Beautify Volume overrides in Unity priority order."""
import math


# Scalar domains come from the target post-processing controls. A serialized
# slider on an inactive effect is retained by the source record, never applied.
_SLIDERS = {
    "bloomIntensity": ("bloomStrength", 0, 2),
    "bloomThreshold": ("bloomThreshold", 1, 8),
    "bloomSpread": ("bloomScatter", .5, 1),
    "saturate": ("saturation", 1, 2),
    "contrast": ("contrast", 1, 2),
}
_OPERATORS = ("Linear", "ACESFitted", "ACES", "AGX")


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

    def push(self, effect, values, weight):
        if "disabled" in values:
            if str(values["disabled"]) not in ("0", "1"):
                raise ValueError("Invalid Beautify disabled override")
            self.values["disabled"] = str(values["disabled"]) == "1"
        if "tonemap" in values:
            operator = _number("tonemap", values["tonemap"], len(_OPERATORS)-1)
            if not operator.is_integer():
                raise ValueError("Invalid Beautify tonemap operator")
            self.values["tonemap"] = _OPERATORS[int(operator)]
            self.owners["tonemap"] = effect
        for key, (_, default, maximum) in _SLIDERS.items():
            if key in values:
                self._blend(key, _number(key, values[key], maximum), default, weight)
        for key in ("brightness", "tonemapExposurePre", "tonemapBrightnessPost"):
            if key in values:
                self._blend(key, _number(key, values[key], 256, 1 / 256), 1, weight)
                self.owners[key] = effect

    def _blend(self, key, value, default, weight):
        previous = self.values.get(key, default)
        self.values[key] = value if weight == 1 else previous + (value - previous) * weight

    def apply(self, compiler, settings):
        values = self.values
        if not values or values.get("disabled"):
            return
        for key, (target, _, _) in _SLIDERS.items():
            if key in values:
                settings[target] = values[key]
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
