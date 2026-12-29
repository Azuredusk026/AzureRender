"""Lower URP cascades and local-light shadow projections to level components."""
import math
from copy import deepcopy

_COMPONENT = "azure.object-shadow"
_TILE_SIZE = 1024  # ObjectShadow page size, in texels.
_FACE_SIZE = _TILE_SIZE // 3  # Six point-light faces in a 3 x 2 grid.
_ATLAS_PAGES = 8
_TIERS = ("Low", "Medium", "High")
_FILTER = {0: 2.5, 1: 1.5, 2: 2.5, 3: 3.5}  # URP ShadowUtils kernel radii.


def _cascades(pipeline):
    fractions = {}
    if not pipeline.get("m_MainLightShadowsSupported", 1):
        return fractions
    for count in (2, 4):
        field = f"m_Cascade{count}Split"
        if field not in pipeline:
            continue
        raw = pipeline[field]
        try:
            values = [float(raw)] if count == 2 else [float(raw[c]) for c in "xyz"]
            if any(not a < b for a, b in zip([0.] + values, values + [1.])):
                raise ValueError
        except (KeyError, ValueError, TypeError) as exc:
            # Unused tiers in older exports can contain zero placeholders.
            if pipeline.get("m_ShadowCascadeCount", count) != count:
                continue
            raise ValueError("Invalid URP " + field) from exc
        fractions[str(count)] = values
    return fractions


def _point_tangent(resolution, soft):
    # URP AdditionalLightsShadowCasterPass.GetPointLightShadowFrustumFovBiasInDegrees.
    # These are source cube-face guard angles, not the native atlas padding.
    tiers = ((16, 43., 0.), (32, 18.55, 9.35), (64, 8.63, 4.07), (128, 4.13, 1.77),
             (256, 2.03, .85), (512, 1., .39), (1024, .5, .17))
    guard = next((base + (extra if soft else 0) for size, base, extra in tiers if 8 < resolution <= size), 4.)
    return math.tan(math.radians((90 + guard) / 2))


def _project(light, pipeline):
    shadow = light["shadow"]
    if not shadow["type"] or shadow.get("strength", 1) == 0:
        return None
    if not pipeline.get("m_AdditionalLightShadowsSupported"):
        return "pipeline-disabled"
    point = light["type"] == "point"
    if light["radius"] <= 0 or (not point and not 0 < light["outerCone"] < 1.5707):
        return "unsupported-cone"
    near = shadow.get("nearPlane", 0)
    if not 0 <= near < light["radius"] or near > 100000:
        return "invalid-shadow-near"
    if shadow.get("strength", 1) != 1:
        return "partial-shadow-strength"
    extra = light.get("additional", {})
    if extra.get("m_CustomShadowLayers"):
        return "custom-shadow-layers"
    tier = extra.get("m_AdditionalLightsShadowResolutionTier", 1)
    resolution = (pipeline.get("m_AdditionalLightsShadowResolutionTier" + _TIERS[tier])
                  if tier in range(3) else shadow.get("customResolution") if tier == -1 else None)
    if not resolution or resolution <= 0:
        return "unknown-shadow-resolution"
    if extra.get("m_UsePipelineSettings", 1):
        depth, normal = pipeline.get("m_ShadowDepthBias"), pipeline.get("m_ShadowNormalBias")
    else:
        depth, normal = shadow.get("bias"), shadow.get("normalBias")
    # URP disables normal offsets along cubemap seams.
    if point:
        normal = 0
    if depth is None or normal is None:
        return "unknown-shadow-bias"
    soft = shadow["type"] == 2 and pipeline.get("m_SoftShadowsSupported")
    quality = extra.get("m_SoftShadowQuality", 0)
    # ShadowUtils.GetShadowBias uses the component tier directly, while the
    # filter resolves UsePipelineSettings through the active pipeline asset.
    kernel = quality or pipeline.get("m_SoftShadowQuality", 0)
    if kernel not in _FILTER or quality not in _FILTER:
        return "unknown-soft-shadow-quality"
    span = _point_tangent(resolution, shadow["type"] == 2) if point else math.tan(light["outerCone"])
    metres = span * light["radius"] / resolution
    bias = metres * (_FILTER[quality] if soft else 1)
    radius = _FILTER[kernel] * (_FACE_SIZE if point else _TILE_SIZE) / resolution if soft else 0
    if not (0 <= radius <= 64 and 0 <= depth * bias <= 100 and 0 <= normal * bias <= 100):
        return "unsupported-projection-range"
    settings = {"enabled": True, "lightBias": depth * bias, "normalBias": normal * bias,
                "filterRadiusX": radius, "filterRadiusY": radius}
    if near:
        settings["localNear"] = near
    return {"resolution": resolution, "settings": settings}


def plan_shadows(pipeline, scenarios):
    """Only bind invariant projections. The scenario still owns the light enable bit."""
    projected, unsupported, choices, kinds = {}, {}, {}, {}
    active = []
    for entry in scenarios:
        current = set()
        active.append(current)
        for lamp in entry["lights"]:
            if (lamp["type"] not in ("spot", "point") or not lamp["active"] or lamp["bakedOnly"]
                    or lamp["intensity"] <= 0 or pipeline.get("m_AdditionalLightsRenderingMode") == 0):
                continue
            key = lamp["id"]
            if kinds.setdefault(key, lamp["type"]) != lamp["type"]:
                raise ValueError("Changing local shadow light type for " + key)
            current.add(key)
            value = _project(lamp, pipeline)
            if key in choices and choices[key] != value:
                value = "varying-shadow-projection"
            choices[key] = value
    for key, value in choices.items():
        if isinstance(value, dict):
            projected[key] = value
        elif value:
            unsupported[key] = value
    # The atlas is assigned after light selection. Disjoint presets can share
    # pages. Never allocate an arbitrary subset of an overfull selection.
    overflow = set()
    for group in active:
        pages = group.intersection(projected)
        if len(pages) > _ATLAS_PAGES:
            overflow.update(pages)
    mixed = any(kinds[key] == "point" for key in overflow)
    for key in sorted(overflow):
        projected.pop(key)
        unsupported[key] = "local-shadow-atlas-capacity" if mixed else "spot-atlas-capacity"
    return {"cascadeFractions": _cascades(pipeline), "recordOnly": unsupported,
            "spots": {k: v for k, v in projected.items() if kinds[k] == "spot"},
            "points": {k: v for k, v in projected.items() if kinds[k] == "point"}}


def _component(projection):
    return {"type": _COMPONENT, "version": 1, "data": deepcopy(projection["settings"])}


def _projections(plan):
    for kind in ("spots", "points"):
        yield from plan.get(kind, {}).items()


def apply_shadows(level, plan, previous=None):
    """Refresh owned projections without replacing user-authored components."""
    previous = previous or {}
    settings = level.setdefault("renderSettings", {})
    if plan["cascadeFractions"]:
        settings["shadowCascadeFractions"] = deepcopy(plan["cascadeFractions"])
    elif settings.get("shadowCascadeFractions") == previous.get("cascadeFractions"):
        settings.pop("shadowCascadeFractions", None)
    nodes = {row["id"]: row for row in level["nodes"]}
    owners = {light["id"]: light["nodeId"] for light in level.get("lights", []) if "nodeId" in light}
    for key, prior in _projections(previous):
        components = nodes.get(owners.get(key), {}).get("components", {})
        if components.get(_COMPONENT) == _component(prior):
            components.pop(_COMPONENT)
    for key, projection in _projections(plan):
        owner = owners.get(key)
        if owner not in nodes:
            raise ValueError("Missing shadow projection owner for " + key)
        node = nodes[owner]
        components = node.setdefault("components", {})
        projected = _component(projection)
        if (node.get("resourceId") or "azure.renderable" in components or
                components.get(_COMPONENT, projected) != projected):
            raise ValueError("Conflicting shadow projection on " + owner)
        components[_COMPONENT] = projected
