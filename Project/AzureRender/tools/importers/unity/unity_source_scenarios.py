"""Compile time-dependent Unity lighting, weather and post processing for the normal Player."""
from __future__ import annotations

from types import SimpleNamespace
import re

from unity_environment import compile_volumes
from unity_light_sources import SceneLights
from unity_shadow_projection import apply_shadows, plan_shadows
from unity_scenarios import probe_grid, scenario_lighting
from unity_source import external, local
from unity_source_atmosphere import Atmospheres
from unity_volume_types import volume_type
from unity_urp_display import camera_output

# Identity values prevent the edit-time scene's last Volume from bleeding into another selection.
_IDENTITY = {"exposure": 0, "contrast": 1, "saturation": 1, "gradeLift": [0.] * 3, "gradeGamma": [1.] * 3,
             "tint": [1.] * 3, "toneMapping": False, "toneCurve": "neutral", "bloomEnabled": False,
             "bloomStrength": 0, "bloomThreshold": 1, "bloomScatter": .7, "vignetteStrength": 0,
             "whiteBalance": [0., 0.], "vibrance": 0, "sceneLinearGrade": False, "sceneTint": [1.] * 3}


def shadow_settings(pipeline, sources):
    active = [row for row in sources if row["shadow"]["type"] and row["shadow"]["strength"] > 0]
    if not active or not pipeline.get("m_MainLightShadowsSupported", 1):
        return {"render.mainLightShadowQuality": 0}
    result = {}
    if "m_MainLightShadowmapResolution" in pipeline:
        resolution = int(pipeline["m_MainLightShadowmapResolution"])
        result["render.mainLightShadowQuality"] = 2 if resolution >= 4096 else 1
    # The project default covers cameras with no active scenario. A selected
    # main light overrides it with its own URP filter, including hard shadows.
    filters = []
    for row in active:
        if row["shadow"]["type"] == 2 and pipeline.get("m_SoftShadowsSupported", 1):
            quality = row.get("additional", {}).get("m_SoftShadowQuality", 0) or pipeline.get("m_SoftShadowQuality", 0)
            if type(quality) is not int or quality not in range(4):
                raise ValueError("Invalid m_SoftShadowQuality for the main light")
            filters.append((0, 3, 4, 5)[quality])
        else:
            filters.append(1)
    result["render.mainLightShadowFilter"] = max(filters)
    return result


def _volumes(lights, name):
    c = lights.compiler
    chosen = []
    for transform, obj in lights.volumes:
        v = obj.data
        if (not lights.active(transform, name) or int(v.get("m_Enabled", 1)) == 0
                or not int(v.get("isGlobal", v.get("m_IsGlobal", 1)))
                or float(v.get("weight", v.get("m_Weight", 1))) == 0):
            continue
        if volume_type(c.project, obj) == "Volume":
            chosen.append(obj)
    target = SimpleNamespace(project=c.project, output=c.output, settings={}, environment=[])
    camera = camera_output(lights, name)
    compile_volumes(target, chosen, camera=camera)
    for row in target.environment:
        if row["type"] == "Volume":
            row["components"] = [v.source_id for v in chosen if
                                 local(v.data.get("sharedProfile", v.data.get("m_SharedProfile"))) == row["fileID"]]
    post = {**_IDENTITY, **target.settings}
    distance = lights.pipeline["pipeline"].get("m_ShadowDistance")
    if distance is not None and distance > 0:
        post["shadowDistance"] = distance
    return post, target.environment, camera


def _bloom_levels(environment):
    levels = 0
    for row in environment:
        for effect in row.get("effects", ()):
            values = effect.get("overrides", {})
            if (effect["type"] != "Beautify" or not effect.get("active") or int(values.get("disabled", 0))
                    or float(values.get("bloomIntensity", 0)) <= 0):
                continue
            # A Beautify profile records independently addressable levels, including default weights.
            params = effect["parameters"]
            count = 0
            while f"bloomWeight{count}" in params:
                count += 1
            levels = max(levels, min(6, count))
    return levels


def _lighting_data(compiler):
    result = []
    for obj in compiler.docs.values():
        if obj.kind != "LightmapSettings":
            continue
        ref = obj.data.get("m_LightingDataAsset")
        if local(ref) == "0":
            continue
        asset = external(compiler.project, ref, "LightingDataAsset")
        data = asset.data
        record = {"source": compiler.project.relative(asset.path), "fileID": asset.source_id,
                  "lightmaps": len(data.get("m_Lightmaps", ())),
                  "renderers": len(data.get("m_LightmappedRendererData", ())),
                  "bakedLights": len(data.get("m_LightBakingOutputs", ()))}
        for kind, link in (("LightProbes", data.get("m_LightProbes")),
                           ("LightingSettings", obj.data.get("m_LightingSettings"))):
            if local(link) != "0":
                item = external(compiler.project, link, kind)
                record[kind] = {"source": compiler.project.relative(item.path), "fileID": item.source_id}
        result.append(record)
    return result


def _probe_source(compiler, assets):
    project = compiler.project
    sources = {}
    for entry in assets:
        if "LightProbes" in entry:
            ref = entry["LightProbes"]
            source = project.objects(project.root / ref["source"])[ref["fileID"]]
            sources[source.path, source.source_id] = source
    for obj in compiler.docs.values():
        if obj.kind == "LightmapSettings" and local(obj.data.get("m_LightProbes")) != "0":
            source = external(project, obj.data["m_LightProbes"], "LightProbes")
            sources[source.path, source.source_id] = source
    if len(sources) > 1:
        raise ValueError("Ambiguous light probe topology for scenario refresh")
    return next(iter(sources.values()), None)


def _refresh_grids(compiler, assets):
    """Rebuild the same SH payloads as a fresh import, without recompiling meshes."""
    topology = _probe_source(compiler, assets)
    project = compiler.project
    for group in compiler.lightmap_scenarios:
        for variant in group["variants"]:
            owner = project.objects(project.root / variant["source"])[str(variant["fileID"])]
            rows = owner.data["sceneLightingData"].get("lightProbes")
            if rows:
                grid, sampling = probe_grid(compiler, owner, rows, topology)
                if grid:
                    variant.update(irradianceVolume=grid, sampling=sampling)
                    continue
            if "irradianceVolume" in variant:
                raise ValueError("Missing source probe grid for " + variant["name"])


def _baked(compiler, variant):
    project = compiler.project
    src = project.root / variant["source"]
    owner = project.objects(src)[str(variant["fileID"])]
    data = owner.data["sceneLightingData"]
    rows = data.get("rendererDatas", [])
    if "rendererDatas" in variant:
        def keys(records):
            return [(r["objectId"], int(r["lightmapIndex"])) for r in records]
        if keys(rows) != keys(variant["rendererDatas"]):
            raise ValueError("Unity baked draw layout changed. Reimport lightmap geometry.")
    maps = {}
    for field in ("lightmapsLight", "lightmapsDirectional", "lightmapsShadowmask"):
        maps[field] = [project.relative(project.resolve(p)) for p in data.get(field, []) if local(p) != "0"]
    record = {"source": project.relative(src), "fileID": owner.source_id, "rows": len(rows),
              "probes": len(data.get("lightProbes", [])), "textures": maps,
              "coverage": variant.get("coverage", {}), "sampling": variant.get("sampling", {}),
              "environment": data.get("environmentSettings", {})}
    if "irradianceVolume" in variant:
        record["irradianceVolume"] = variant["irradianceVolume"]
    return data, record


def _idle_transitions(compiler):
    """A fully closed threshold on a transition pass has no steady-state color or shadow."""
    result = set()
    project = compiler.project
    for renderer in compiler.docs.values():
        if renderer.kind != "MeshRenderer":
            continue
        refs = renderer.data.get("m_Materials", [])
        if len(refs) != 1 or not refs[0].get("guid"):
            continue
        mat = external(project, refs[0], "Material")
        saved = mat.data.get("m_SavedProperties", {})
        if not any("_Threshold" in r and float(r["_Threshold"]) == 0 for r in saved.get("m_Floats", [])):
            continue
        shader = mat.data.get("m_Shader", {})
        if shader.get("guid") not in project.paths:
            continue
        path = project.resolve(shader)
        if path.suffix.lower() == ".shader" and re.search(
                r'\bShader\s+"[^"]*Transition"', project.read(path)[:8192].decode("utf-8-sig", errors="replace")):
            result.add(compiler.owners[local(renderer.data["m_GameObject"])])
    return result


def apply_visibility(level, visibility):
    """Use the same authored state for initial draws and equipment resets."""
    for node in level["nodes"]:
        if node["id"] in visibility:
            renderable = node.get("components", {}).get("azure.renderable")
            if renderable:
                visible = visibility[node["id"]]
                renderable.setdefault("data", {})["visible"] = visible
                originals = level.get("unityEquipment", {}).get("visibility", {})
                if node["id"] in originals:
                    originals[node["id"]] = visible


class SourceScenarios:
    def __init__(self, compiler, spec):
        self.compiler = compiler
        self.lights = SceneLights(compiler, compiler.variant_sets, spec.get("activationSources", []))
        self.sky = Atmospheres(self.lights, spec)
        self.transitions = _idle_transitions(compiler)
        self.renderers = {row["transform"]: row for row in self.lights.renderers}
        self.bindings = {r["transform"]: r["node"] for r in compiler.bindings if "meshNode" not in r}
        self.audit = {"schemaVersion": 1, "pipeline": self.lights.pipeline, "activations": self.lights.activations,
                      "renderers": self.lights.renderers, "lightingData": _lighting_data(compiler),
                      "idleTransitions": sorted(self.transitions), "scenarios": {}}

    def _visible(self, name):
        result = {}
        for tr, node in self.bindings.items():
            chain = self.lights.ancestry(tr)
            if self.transitions.intersection(chain) or self.sky.mobile.intersection(chain):
                result[node] = False
            elif any(item in self.lights.roots or item in self.lights.activations for item in chain):
                row = self.renderers.get(tr)
                if row:
                    result[node] = row["enabled"] and row["casting"] != 3 and self.lights.active(tr, name)
        return result

    def generate(self, variant):
        name = variant["name"]
        data, bake = _baked(self.compiler, variant)
        sources = self.lights.select(name, data.get("lightSourceDatas", []))
        post, volumes, camera = _volumes(self.lights, name)
        shadows = shadow_settings(self.lights.pipeline["pipeline"], [sources["main"]])
        if "render.mainLightShadowFilter" in shadows:
            post["shadowFilter"] = shadows["render.mainLightShadowFilter"]
        sky, atmosphere = self.sky.select(name, bake["environment"])
        if sky.get("cloudLighting"):
            sky.setdefault("cloudLightDirection", sources["mainLight"]["direction"])
        visibility = self._visible(name)
        # Only static sky substitutes belong to the sky patch. Inactive platform rigs
        # retain their own Animator and are selected during equipment compilation.
        hidden = sorted(node for tr, node in self.bindings.items()
                        if tr in self.transitions or self.sky.mobile.intersection(self.lights.ancestry(tr)))
        if hidden:
            sky["replaceNodes"] = hidden
        self.audit["scenarios"][name] = {"main": sources["main"], "lights": sources["lights"],
                                         "volumes": volumes, "camera": camera, "atmosphere": atmosphere, "bake": bake,
                                         "visibility": visibility}
        return {"mainLight": sources["mainLight"], "interiorLights": sources["interiorLights"],
                "sky": sky, "renderSettings": post}

    def apply(self, level, name, previous=None, previous_sky=None):
        scenario = scenario_lighting(self.compiler, name)
        settings = level.setdefault("renderSettings", {})
        self.sky.images.apply(settings, previous_sky)
        level["lightingScenario"] = scenario
        for key in _IDENTITY.keys() | scenario["renderSettings"].keys():
            settings.pop(key, None)
        sky = scenario["sky"]
        settings.update(skyMode=2, skyColor=sky["color"], skyIntensity=sky["intensity"])
        record = self.audit["scenarios"][name]
        if "irradianceVolume" in record["bake"]:
            level["irradianceVolume"] = record["bake"]["irradianceVolume"]
        apply_visibility(level, record["visibility"])
        apply_shadows(level, self.audit["shadowProjection"], previous)
        # All variants share the same positions and cone angles. The scenario supplies live intensities.
        lights = {row["id"]: row for row in self.lights.lights}
        for item in level.get("lights", []):
            source = lights.get(item["id"])
            if source:
                item.update(color=source["color"], intensity=source["intensity"], enabled=False)
                if source["type"] in ("point", "spot"):
                    item["radius"] = source["radius"]
                if source["type"] == "spot":
                    item["shape"].update(innerCone=source["innerCone"], outerCone=source["outerCone"])


def compile_lighting(compiler, *, refresh_probes=False):
    config = compiler.runtime_config
    if "sourceLighting" not in config:
        return None
    spec = config["sourceLighting"]
    if (not isinstance(spec, dict) or spec.get("schemaVersion") != 1
            or spec.keys() - {"schemaVersion", "activationSources", "weatherEnum", "shaderBundle"}
            or not isinstance(spec.get("activationSources", []), list)
            or ("shaderBundle" in spec and (not isinstance(spec["shaderBundle"], str) or not spec["shaderBundle"]))
            or not isinstance(spec.get("weatherEnum", ""), str)):
        raise ValueError("Expected Unity sourceLighting version 1 and source bindings only")
    source = SourceScenarios(compiler, spec)
    if refresh_probes:
        _refresh_grids(compiler, source.audit["lightingData"])
    table = {}
    for group in compiler.lightmap_scenarios:
        for variant in group["variants"]:
            name = variant["name"]
            if name in table:
                raise ValueError("Duplicate lighting variant " + name)
            table[name] = source.generate(variant)
    if not table:
        raise ValueError("Expected a Unity lightmap scenario group")
    config["lightingScenarios"] = table
    settings = config.setdefault("projectSettings", {})
    records = list(source.audit["scenarios"].values())
    if source.sky.images.settings:
        source.audit["skyMaterial"] = source.sky.images.settings
    source.audit["shadowProjection"] = plan_shadows(source.lights.pipeline["pipeline"], records)
    if all(r["camera"].get("antiAliasing") == 1 for r in records):
        settings.setdefault("render.antiAliasing", 1)
    settings.update(shadow_settings(source.lights.pipeline["pipeline"], [r["main"] for r in records]))
    levels = max(_bloom_levels(row["volumes"]) for row in records)
    if levels:
        settings.update({"render.bloomPyramidLevels": levels, "render.bloomWide": True})
    for group in compiler.lightmap_scenarios:
        for variant in group["variants"]:
            variant["lightingScenario"] = scenario_lighting(compiler, variant["name"])
    return source
