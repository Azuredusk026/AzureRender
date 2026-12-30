"""Read authored Unity image sampling independently of the surface's color space."""
import json
import math
from hashlib import sha256

from unity_shaderlab import texture_settings
from unity_source import external


_WRAP = ("repeat", "clamp", "mirror")
_FILTER = ("nearest", "linear", "linear")


def _number(value, key, low, high, *, integer=False):
    try:
        number = float(value)
    except (TypeError, ValueError) as exc:
        raise ValueError("Invalid Unity texture setting " + key) from exc
    if (isinstance(value, bool) or not math.isfinite(number) or not low <= number <= high
            or (integer and not number.is_integer())):
        raise ValueError("Unsupported Unity texture setting " + key)
    return int(number) if integer else number


def sampling_options(fields, mipmaps=None):
    """Unity bilinear filtering selects one mip. Trilinear filtering interpolates levels."""
    if not isinstance(fields, dict):
        raise ValueError("Invalid Unity textureSettings")
    settings = {}
    if mipmaps is not None:
        enabled = _number(mipmaps, "enableMipMap", 0, 1, integer=True)
        settings["mipPolicy"] = "generate" if enabled else "none"
    mode = _number(fields.get("filterMode", -1), "filterMode", -1, 2, integer=True)
    if mode >= 0:
        settings.update(filter=_FILTER[mode], mipFilter="linear" if mode == 2 else "nearest")
    for axis in ("wrapU", "wrapV"):
        raw = fields.get(axis, fields.get("wrapMode", -1))
        index = _number(raw, axis, -1, 2, integer=True)
        if index >= 0:
            settings[axis] = _WRAP[index]
    aniso = _number(fields.get("aniso", -1), "aniso", -1, 16, integer=True)
    if aniso >= 0:
        settings["anisotropy"] = max(1, aniso)
    if "mipBias" in fields:
        settings["mipBias"] = _number(fields["mipBias"], "mipBias", -16, 16)
    return settings


def source_sampling(project, reference):
    path = project.resolve(reference)
    if path.suffix.lower() == ".asset":
        data = external(project, reference, "Texture2D").data
        count = data.get("m_MipCount")
        enabled = int(_number(count, "m_MipCount", 1, 32, integer=True) > 1) if count is not None else None
        native = data.get("m_TextureSettings", {})
        if not isinstance(native, dict):
            raise ValueError("Invalid Texture2D m_TextureSettings")
        fields = {key: native["m_" + key[0].upper() + key[1:]]
                  for key in ("filterMode", "aniso", "mipBias", "wrapU", "wrapV", "wrapMode")
                  if "m_" + key[0].upper() + key[1:] in native}
        return sampling_options(fields, enabled)
    meta = texture_settings(project, path)
    top = meta.get("enableMipMap")
    enabled = meta.get("mipmaps", {}).get("enableMipMap", top)
    if top is not None and str(top) != str(enabled):
        raise ValueError("Conflicting TextureImporter enableMipMap overrides")
    return sampling_options(meta.get("textureSettings", {}), enabled)


def image_registry(compiler):
    """Share the view identities across renderer materials and equipment in one import."""
    if not hasattr(compiler, "_unity_image_settings"):
        compiler._unity_image_settings = {}
    return compiler._unity_image_settings


def image_key(fingerprint, suffix, settings, registry):
    """Keep the original content key, separating incompatible uses of identical encoded bytes."""
    name = "image-" + fingerprint[:20] + suffix
    if registry.setdefault(name, settings) != settings:
        encoded = json.dumps(settings, sort_keys=True, separators=(",", ":"), allow_nan=False)
        fingerprint = sha256(("unity:sampler:" + fingerprint + ":" + encoded).encode()).hexdigest()
        name = "image-" + fingerprint[:20] + suffix
        if registry.setdefault(name, settings) != settings:
            raise ValueError("Conflicting Unity texture settings for " + name)
    return name, fingerprint
