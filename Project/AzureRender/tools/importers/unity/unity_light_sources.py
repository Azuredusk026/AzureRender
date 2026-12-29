"""Resolve authored light poses, shadow settings and the active Unity hierarchy."""
from __future__ import annotations

import math
import re

import numpy as np

from unity_environment import native_number, transform_matrix
from unity_launch import _code
from unity_mesh import rotation, vector
from unity_project_settings import linear_project, read_settings
from unity_source import external, local
from unity_volume_types import volume_type


def _finite(raw):
    value = float(raw)
    if not math.isfinite(value):
        raise ValueError("Nonfinite Unity lighting input")
    return value


def _flag(raw):
    if str(raw) not in ("0", "1"):
        raise ValueError("Expected a Unity lighting flag")
    return str(raw) == "1"


def pipeline_settings(project):
    """Read the selected render pipeline without expanding the Assets/ trust boundary."""
    digests = {}

    graphics = read_settings(project, "GraphicsSettings", digests)
    quality = read_settings(project, "QualitySettings", digests)
    ref = graphics.get("m_CustomRenderPipeline")
    if quality:
        rows = quality.get("m_QualitySettings", [])
        index = int(quality["m_CurrentQuality"])
        if not 0 <= index < len(rows):
            raise ValueError("Invalid active quality index")
        override = rows[index].get("customRenderPipeline")
        if local(override) != "0":
            ref = override
    result = {"settings": digests, "linearSpace": linear_project(project, digests),
              "linearIntensity": _flag(graphics.get("m_LightsUseLinearIntensity", 0)),
              "colorTemperature": _flag(graphics.get("m_LightsUseColorTemperature", 0)), "pipeline": {}}
    if local(ref) != "0":
        obj = external(project, ref, "MonoBehaviour")
        result.update(source=project.relative(obj.path), fileID=obj.source_id)
        result["pipeline"] = {k: native_number(v) for k, v in obj.data.items()
                              if k.startswith(("m_Shadow", "m_MainLight", "m_AdditionalLight", "m_SoftShadow",
                                               "m_Cascade", "m_MSAA", "m_RenderScale"))}
    return result


def _startup(compiler, sources):
    """Compile opt-in, literal Awake statements. Never evaluate user code or arbitrary branches."""
    result = {}
    if not isinstance(sources, (tuple, list)) or not all(isinstance(s, str) for s in sources):
        raise ValueError("Expected an array of Unity activation script sources")
    if not sources:
        return result
    project = compiler.project
    indexed = {project.relative(path): guid for guid, path in project.paths.items() if path.suffix == ".cs"}
    for source in sources:
        if source not in indexed:
            raise ValueError("Unknown Unity activation script: " + source)
        owners = [o for o in compiler.docs.values() if o.kind == "MonoBehaviour"
                  and o.data.get("m_Script", {}).get("guid", "").lower() == indexed[source]]
        if not owners:
            raise ValueError("Unbound Unity activation script: " + source)
        path = project.resolve(owners[0].data["m_Script"])
        code = _code(project.read(path).decode("utf-8-sig"))
        calls = re.findall(r"voidAwake\(\)\{([^{}]*)\}", code)
        switch = re.compile(r"(?:this\.)?(\w+)\.SetActive\((?:value:)?(true|false)\);")
        if len(calls) != 1 or not calls[0] or switch.sub("", calls[0]):
            raise ValueError("Awake must contain only literal GameObject.SetActive calls in " + source)
        for obj in owners:
            if not _flag(obj.data.get("m_Enabled", 1)):
                continue
            for field, value in switch.findall(calls[0]):
                key = compiler.owners.get(local(obj.data.get(field)))
                if not key or key in result:
                    raise ValueError("Missing or ambiguous Awake target: " + field)
                result[key] = value == "true"
    return result


def _direction(transforms, parents):
    # Unity Transform.forward composes rotations only. Multiplying by the full
    # world matrix would skew the ray for scaled or mirrored parents.
    ray = np.array([0., 0., -1.])
    for key in parents:
        x, y, z, w = rotation(transforms[key].data.get("m_LocalRotation", {}))
        axis = np.array([x, y, z])
        ray += 2 * np.cross(axis, np.cross(axis, ray) + w * ray)
    return (ray / np.linalg.norm(ray)).tolist()


def _shadow(data):
    saved = data.get("m_Shadows", {})
    result = {"type": int(saved.get("m_Type", 0))}
    if result["type"] not in (0, 1, 2):
        raise ValueError("Invalid light shadow type")
    for field in ("Strength", "Bias", "NormalBias", "NearPlane", "Resolution", "CustomResolution"):
        if "m_" + field in saved:
            result[field[0].lower()+field[1:]] = _finite(saved["m_" + field])
    return result


class SceneLights:
    """World-space source and receiver records shared by all time-of-day variants."""

    def __init__(self, compiler, variants=(), activation_sources=()):
        self.compiler = compiler
        self.pipeline = pipeline_settings(compiler.project)
        self.activations = _startup(compiler, activation_sources)
        self.roots = {}
        for group in variants:
            for name, entry in group["variants"].items():
                root = str(entry["root"])
                if root not in compiler.transforms or root in self.roots:
                    raise ValueError("Unknown or repeated lighting variant root")
                self.roots[root] = name.casefold()
        self.parents = {}
        self.lights, self.renderers, self.volumes = [], [], []
        self.sun = None
        links, additional = {}, {}
        for obj in compiler.docs.values():
            data = obj.data
            owner = compiler.owners.get(local(data.get("m_GameObject")))
            if obj.kind == "RenderSettings":
                self.sun = local(data.get("m_Sun"))
            elif obj.kind == "Light" and owner:
                self.lights.append(self._light(obj, owner))
            elif obj.kind in ("MeshRenderer", "SkinnedMeshRenderer") and owner:
                mode = int(data.get("m_CastShadows", 1))
                if mode not in (0, 1, 2, 3):
                    raise ValueError("Invalid renderer shadow mode")
                self.renderers.append({"transform": owner, "fileID": obj.source_id, "casting": mode,
                                       "receive": _flag(data.get("m_ReceiveShadows", 1)),
                                       "enabled": _flag(data.get("m_Enabled", 1)),
                                       "layer": int(compiler.objects[local(data["m_GameObject"])].data.get("m_Layer", 0))})
            elif obj.kind == "MonoBehaviour":
                if (owner and ("m_UsePipelineSettings" in data or "m_AdditionalLightsShadowResolutionTier" in data)
                        and volume_type(compiler.project, obj) == "UniversalAdditionalLightData"):
                    if owner in additional:
                        raise ValueError("Duplicate UniversalAdditionalLightData on transform " + owner)
                    fields = ("m_UsePipelineSettings", "m_AdditionalLightsShadowResolutionTier", "m_SoftShadowQuality",
                              "m_RenderingLayers", "m_CustomShadowLayers", "m_ShadowRenderingLayers")
                    additional[owner] = {"fileID": obj.source_id,
                                         **{k: native_number(data[k]) for k in fields if k in data}}
                if "sourceLight" in data and data.get("lightGUID"):
                    key = local(data["sourceLight"])
                    if key in links and links[key] != data["lightGUID"]:
                        raise ValueError("Ambiguous baked light identity")
                    links[key] = data["lightGUID"]
                if owner and ("sharedProfile" in data or "m_SharedProfile" in data):
                    self.volumes.append((owner, obj))
        for row in self.lights:
            if row["transform"] in additional:
                row["additional"] = additional[row["transform"]]
            if row["fileID"] in links:
                row["lightGUID"] = links[row["fileID"]]

    def ancestry(self, key):
        if key not in self.parents:
            chain = []
            parent = key
            while parent != "0":
                if parent in chain or parent not in self.compiler.transforms:
                    raise ValueError("Unknown lighting transform or hierarchy cycle")
                chain.append(parent)
                parent = local(self.compiler.transforms[parent].data.get("m_Father"))
            self.parents[key] = tuple(chain)
        return self.parents[key]

    def active(self, key, name):
        for node in self.ancestry(key):
            if node in self.roots:
                if self.roots[node] != name.casefold():
                    return False
            elif node in self.activations:
                if not self.activations[node]:
                    return False
            else:
                owner = local(self.compiler.transforms[node].data["m_GameObject"])
                if not _flag(self.compiler.objects[owner].data.get("m_IsActive", 1)):
                    return False
        return True

    def _light(self, obj, transform):
        data = obj.data
        path = self.ancestry(transform)
        kind = {0: "spot", 1: "directional", 2: "point", 3: "rectangle", 4: "disc"}.get(int(data.get("m_Type", 2)))
        if not kind:
            raise ValueError("Unsupported Unity light type")
        world = transform_matrix(self.compiler, transform)
        color = vector(data.get("m_Color", {}), "rgb", [1, 1, 1])
        row = {"id": f"node-{transform}-light-{obj.source_id}", "transform": transform, "fileID": obj.source_id,
               "type": kind, "position": [_finite(v) for v in world[:3, 3]], "color": [_finite(v) for v in color],
               "direction": _direction(self.compiler.transforms, path), "enabled": _flag(data.get("m_Enabled", 1)),
               "intensity": _finite(data.get("m_Intensity", 1)), "radius": _finite(data.get("m_Range", 10)),
               "cullingMask": int(data.get("m_CullingMask", {}).get("m_Bits", -1)) & 0xffffffff,
               "renderingLayerMask": int(data.get("m_RenderingLayerMask", 1)),
               "useTemperature": _flag(data.get("m_UseColorTemperature", 0)),
               "colorTemperature": _finite(data.get("m_ColorTemperature", 6500)),
               "bakingMode": int(data.get("m_Lightmapping", 4)), "shadow": _shadow(data)}
        row["bakedOnly"] = row["bakingMode"] == 2
        if kind == "spot":
            row["innerCone"] = math.radians(_finite(data.get("m_InnerSpotAngle", 0))) / 2
            row["outerCone"] = math.radians(_finite(data.get("m_SpotAngle", 30))) / 2
        return row

    def emitter(self, row):
        color = row["color"]
        if self.pipeline["linearIntensity"]:
            color = [n / 12.92 if n <= .04045 else ((n + .055) / 1.055) ** 2.4 for n in color]
        if row["useTemperature"] and self.pipeline["colorTemperature"]:
            # Match the native three-band Planck transform, including a colored source.
            wavelength = (610, 550, 460)
            temperature = row["colorTemperature"]
            if not 1000 <= temperature <= 40000:
                raise ValueError("Invalid light color temperature")
            ratios = [math.expm1(1.4387769e7 / (6500 * nm)) / math.expm1(1.4387769e7 / (temperature * nm))
                      for nm in wavelength]
            color = [c * w / max(ratios) for c, w in zip(color, ratios)]
        return {"intensity": row["intensity"], "color": color}

    def select(self, name, baked=()):
        overrides = {q["lightUID"]: q for q in baked if q.get("lightUID")}
        if len(overrides) != len(baked):
            raise ValueError("Missing or duplicate baked light UID")
        rows, lamps, suns = [], [], []
        additional_mode = self.pipeline["pipeline"].get("m_AdditionalLightsRenderingMode")
        falloff = "inverse-square" if additional_mode is not None else "smooth-inverse-square"
        for original in self.lights:
            row = dict(original)
            override = overrides.get(row.get("lightGUID"))
            if override:
                row["color"] = vector(override.get("color", {}), "rgb", row["color"])
                for key, prop in (("intensity", "intensity"), ("range", "radius"), ("temperature", "colorTemperature")):
                    if key in override:
                        row[prop] = _finite(override[key])
                row["shadow"] = dict(row["shadow"])
                if "shadowType" in override:
                    row["shadow"]["type"] = int(override["shadowType"])
                if "shadowStrength" in override:
                    row["shadow"]["strength"] = _finite(override["shadowStrength"])
            row["active"] = (row["enabled"] and self.active(row["transform"], name) and
                             row["cullingMask"] != 0 and row["renderingLayerMask"] != 0)
            rows.append(row)
            live = row["active"] and not row["bakedOnly"] and row["intensity"] > 0
            if live and row["type"] == "directional":
                suns.append(row)
            elif row["type"] in ("spot", "point"):
                live = live and additional_mode != 0
                lamp = {"id": row["id"], "enabled": live}
                if live:
                    lamp.update(self.emitter(row), radius=row["radius"], falloff=falloff)
                lamps.append(lamp)
        primary = next((item for item in suns if item["fileID"] == self.sun), None)
        if not primary and suns:
            # URP selects the brightest available directional if the scene sun is inactive.
            peak = max(light["intensity"] for light in suns)
            brightest = [light for light in suns if light["intensity"] == peak]
            if len(brightest) == 1:
                primary = brightest[0]
        if not primary:
            raise ValueError("Missing or ambiguous directional light for " + name)
        return {"main": primary, "lights": rows, "interiorLights": lamps,
                "mainLight": dict(self.emitter(primary), direction=primary["direction"], replaceDirectional=True)}
