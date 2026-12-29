"""Bind static Unity volume shapes and sparse override channels to the native world."""

import numpy as np

from unity_mesh import position, vector
from unity_source import component, local


# PostProcessVolumeComponent::Channel, serialized in azure.post-process v1.
CHANNELS = ("exposureEv", "saturation", "contrast", "tint", "lift", "gamma",
            "vignetteStrength", "vignetteInner", "vignetteOuter", "whiteBalanceTemperature",
            "whiteBalanceTint", "lutContribution", "bloomThreshold", "bloomSoftKnee",
            "bloomScatter", "bloomStrength", "toneMode", "fringeGreen", "vibrance")


def bounds(compiler, volume, matrix):
    owner = local(volume.data["m_GameObject"])
    parts = compiler.components[owner]
    shapes = [obj for kind in ("BoxCollider", "SphereCollider") for obj in parts.get(kind, ())
              if obj.data.get("m_Enabled", "1") != "0"]
    if len(shapes) != 1:
        compiler.project.warning(volume, "isGlobal", "local-volume-requires-one-enabled-box-or-sphere")
        return None
    shape = shapes[0]
    data = shape.data
    distance = float(volume.data.get("blendDistance", volume.data.get("m_BlendDistance", 0)))
    center = (matrix @ np.array([*position(data.get("m_Center", {})), 1.]))[:3]
    linear = matrix[:3, :3]
    scale = np.linalg.norm(linear, axis=0)
    if (not np.isfinite(matrix).all() or not np.isfinite(distance) or distance < 0 or
            not np.isfinite(center).all() or not np.all(scale > 0)):
        raise ValueError("Invalid spatial Volume transform or blend distance")
    result = dict(center=center.tolist(), blendDistance=distance)
    if shape.kind == "BoxCollider":
        size = np.array(vector(data.get("m_Size", {}), "xyz", [1, 1, 1]))
        if not np.isfinite(size).all() or not np.all(size > 0):
            raise ValueError("Expected positive spatial Volume box dimensions")
        # Reflections and axis permutations are exact. Reject rotated and sheared
        # boxes instead of extending the effect to every corner of their AABB.
        axes = np.abs(linear / scale)
        if not np.allclose(axes, np.round(axes), atol=1e-6) or not np.allclose(axes.sum(axis=1), 1):
            compiler.project.warning(shape, "m_Size", "rotated-volume-requires-oriented-box")
            return None
        result.update(shape=1, halfExtents=(np.abs(linear) @ size * .5).tolist())
    else:
        radius = float(data.get("m_Radius", .5)) * float(scale.max())
        if not np.isfinite(radius) or radius <= 0:
            raise ValueError("Expected positive spatial Volume radius")
        result.update(shape=2, radius=radius)
    compiler.volume_colliders.add(id(shape))
    return result


def attach(compiler, volume, priority, record, settings, shape, axes, trackballs):
    if "gradeLut" in settings:
        table = settings.pop("gradeLut")
        if "gradeLut" not in compiler.settings:
            compiler.settings.update(gradeLut=table, lutContribution=0)
        elif table != compiler.settings["gradeLut"]:
            compiler.project.warning(volume, "texture", "spatial-volume-requires-multiple-LUTs")
            settings.pop("lutContribution", None)
    if "whiteBalance" in settings:
        values = settings.pop("whiteBalance")
        for i, name in enumerate(("whiteBalanceTemperature", "whiteBalanceTint")):
            if i in axes:
                settings[name] = values[i]
    if "toneMapping" in settings:
        curve = settings.pop("toneCurve", "aces")
        settings["toneMode"] = (2 if curve == "aces" else 1) if settings.pop("toneMapping") else 0
    if "lensDispersion" in settings:
        settings["fringeGreen"], settings["fringeBlue"] = settings.pop("lensDispersion")
    for old, new in (("gradeLift", "lift"), ("gradeGamma", "gamma"), ("exposure", "exposureEv")):
        if old in settings:
            settings[new] = settings.pop(old)
    if "lift" not in trackballs:
        settings.pop("lift", None)
    if "gamma" not in trackballs:
        settings.pop("gamma", None)
    if not ({"lift", "gain"} & trackballs.keys()):
        settings.pop("tint", None)
    mask = sum(1 << i for i, key in enumerate(CHANNELS) if key in settings)
    if not mask:
        return
    if priority > 1000:
        raise ValueError("More than 1001 ordered runtime post-process volumes")
    data = dict(enabled=True, channelMask=mask, weight=record["weight"], priority=priority,
                **shape, **settings)
    owner = compiler.owners[local(volume.data["m_GameObject"])]
    record["binding"] = {"node": "volume-" + str(priority), "data": data}
    compiler.nodes.append({"id": record["binding"]["node"], "parentId": "node-" + owner,
                           "name": "Volume " + volume.source_id,
                           "components": {"azure.post-process": component("azure.post-process", data)}})
