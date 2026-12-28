"""Lower independent lighting bakes into loadable levels sharing geometry and controllers."""
from collections import defaultdict
from copy import deepcopy
from dataclasses import dataclass, field
from hashlib import sha256
import math

import numpy as np

from unity_lightmap_uv import collapsed_chart
from unity_mesh import vector
from unity_probes import irradiance
from unity_reflections import probe_texture
from unity_source import Object, local, write_json
from unity_variants import apply as apply_variants


def scenario_lighting(compiler, name):
    """Validate optional per-scenario native lighting data.

    The importer records this contract even when the current host cannot yet
    consume every field. This keeps direction, colour temperature, sky and
    interior-light switches available to the native renderer without baking
    project names into the compiler.
    """
    table = getattr(compiler, "runtime_config", {}).get("lightingScenarios", {})
    if not isinstance(table, dict) or name not in table:
        return None
    value = table[name]
    if not isinstance(value, dict):
        raise ValueError(f"lightingScenarios.{name} requires an object")

    def vector_field(parent, key, size):
        raw = parent.get(key)
        if not isinstance(raw, list) or len(raw) != size:
            raise ValueError(f"lightingScenarios.{name}.{key} requires {size} numbers")
        result = [float(item) for item in raw]
        if not all(math.isfinite(item) for item in result):
            raise ValueError(f"lightingScenarios.{name}.{key} contains a non-finite number")
        return result

    result = {"schemaVersion": 1}
    main = value.get("mainLight")
    if main is not None:
        if not isinstance(main, dict):
            raise ValueError(f"lightingScenarios.{name}.mainLight requires an object")
        row = {}
        if "direction" in main:
            row["direction"] = vector_field(main, "direction", 3)
        if "color" in main:
            row["color"] = vector_field(main, "color", 3)
        for key, low, high in (("colorTemperature", 1000, 40000), ("intensity", 0, 64)):
            if key in main:
                number = float(main[key])
                if not math.isfinite(number) or not low <= number <= high:
                    raise ValueError(f"lightingScenarios.{name}.mainLight.{key} is outside its range")
                row[key] = number
        result["mainLight"] = row
    sky = value.get("sky")
    if sky is not None:
        if not isinstance(sky, dict):
            raise ValueError(f"lightingScenarios.{name}.sky requires an object")
        row = {}
        if "color" in sky:
            row["color"] = vector_field(sky, "color", 3)
        if "intensity" in sky:
            number = float(sky["intensity"])
            if not math.isfinite(number) or not 0 <= number <= 32:
                raise ValueError(f"lightingScenarios.{name}.sky.intensity is outside [0,32]")
            row["intensity"] = number
        result["sky"] = row
    interior = value.get("interiorLights", [])
    if not isinstance(interior, list):
        raise ValueError(f"lightingScenarios.{name}.interiorLights requires an array")
    result["interiorLights"] = []
    for row in interior:
        if not isinstance(row, dict) or not isinstance(row.get("id"), str):
            raise ValueError(f"lightingScenarios.{name}.interiorLights entries require id")
        item = {"id": row["id"], "enabled": bool(row.get("enabled", True))}
        if "intensity" in row:
            number = float(row["intensity"])
            if not math.isfinite(number) or not 0 <= number <= 64:
                raise ValueError(f"lightingScenarios.{name}.interiorLights intensity is outside [0,64]")
            item["intensity"] = number
        if "color" in row:
            item["color"] = vector_field(row, "color", 3)
        result["interiorLights"].append(item)
    return result


def scenario_environment(compiler, obj, lighting, variant):
    """The global reflection belongs to the project, independent of local probe volumes."""
    field = "skyboxReflectionTexture"
    refs = lighting.get(field, [])
    if isinstance(refs, dict):
        refs = [refs]
    if not isinstance(refs, list) or any(not isinstance(ref, dict) for ref in refs):
        raise ValueError("Expected scenario environment texture references")
    sources = {(ref.get("guid", ""), local(ref)): ref for ref in refs if local(ref) != "0"}
    if len(sources) > 1:
        compiler.project.warning(obj, field, "ambiguous-scenario-environment")
    elif sources:
        record = {}
        uri = probe_texture(compiler, obj, next(iter(sources.values())), field, record, global_environment=True)
        if uri:
            variant["skyboxReflectionTexture"] = record["textureSource"]
            variant["renderEnvironment"] = {"schemaVersion": 1, "asset": uri}


def uv_stream(model, index):
    accessor = model.data["accessors"][index]
    view = model.data["bufferViews"][accessor["bufferView"]]
    if accessor["type"] != "VEC2" or accessor["componentType"] != 5126:
        raise ValueError("Scenario requires a packed UV stream")
    return np.frombuffer(model.buffer, "<f4", offset=view["byteOffset"], count=2*accessor["count"]).reshape(-1, 2)


def apply_atlas(document, texture, st, coordinates):
    if document.get("animations") or document.get("skins"):
        raise ValueError("Scenario lightmap requires static geometry")
    materials = document.setdefault("materials", [])
    textures, images = document.setdefault("textures", []), document.setdefault("images", [])
    binding = {"schemaVersion": 1, "texture": len(textures), "scaleOffset": st, "intensity": 1}
    textures.append({"source": len(images)})
    images.append({"uri": texture.removeprefix("assets:/")})
    for prim, accessor in zip(document["meshes"][0]["primitives"], coordinates):
        if prim.get("targets"):
            raise ValueError("Scenario lightmap requires non-morphing geometry")
        prim["attributes"]["TEXCOORD_1"] = accessor
        if "material" not in prim:
            prim["material"] = len(materials)
            materials.append({"name": "Baked surface"})
        mat = materials[prim["material"]]
        profile = mat.get("extras", {}).get("azureRenderMaterial", {})
        if (mat.get("alphaMode") == "MASK" or profile.get("class", "generic") != "generic" or
                profile.get("surface") or profile.get("diffuseRamp") or profile.get("faceSdf") or
                "KHR_materials_transmission" in mat.get("extensions", {}) or "occlusionTexture" in mat):
            raise ValueError("Scenario lightmap requires a free style mask on a generic surface")
        mat.setdefault("extras", {})["azureLightmap"] = binding


def probe_grid(compiler, obj, rows, probes):
    positions = [r.get("position", {}) for r in rows]
    source = {"m_Positions": positions}
    # Some bakers serialize just the coefficients per scenario. Only reuse
    # the scene topology when the probe count and order can be preserved.
    if probes is not None:
        data = probes.data
        grid = data.get("m_Data", data.get("m_LightProbes", data))
        original = grid.get("m_Positions", [])
        if len(rows) != len(original):
            raise ValueError("Lighting scenario probe count differs from the scene topology")
        xyz = np.array([vector(p, "xyz") for p in positions])
        if not xyz.any() or np.allclose(xyz, [vector(p, "xyz") for p in original]):
            source = grid
    if not source["m_Positions"] or any(not p for p in source["m_Positions"]):
        raise ValueError("Lighting scenario requires probe positions")
    return irradiance(compiler, Object("LightProbes", {"m_Data": source,
        "m_BakedCoefficients": [r["coefficients"] for r in rows]}, obj.path, obj.source_id))


@dataclass
class Bake:
    name: str
    variant: dict
    owner: Object
    lighting: dict
    models: dict = field(default_factory=dict)
    lights: dict = field(default_factory=dict)


class Scenarios:
    def __init__(self):
        self.sources = {}
        self.probes = None
        self.bakes = []
        self.renderers = defaultdict(list)
        self.coordinates = {}
        self.handled = set()
        self.batch_transforms = {}

    def remember(self, variant, obj, lighting):
        self.sources[variant["source"], variant["fileID"]] = (obj, lighting)

    def remember_batch(self, compiler, identity, row):
        # Only meshes included in the scene bake have atlas-space UVs.
        # Other submeshes of the same static batch can still carry local UV1.
        part, instance = str(identity.get("targetObject", 0)), str(identity.get("targetPrefab", 0))
        renderer = compiler.docs.get(part if instance == "0" else instance+"-"+part)
        if (id(renderer) not in self.renderers or int(row.get("lightmapIndex", -1)) in (-1, -2, 65534, 65535)
                or not int(renderer.data.get("m_StaticBatchInfo", {}).get("subMeshCount", 0))):
            return
        sx, sy, ox, oy = vector(row.get("lightmapST", {}), "xyzw", [1, 1, 0, 0])
        if sx and sy:
            self.batch_transforms[id(renderer)] = (sx, sy, ox, 1-sy-oy)

    @property
    def has_renderer_tables(self):
        return bool(self.renderers)

    def prepare(self, compiler):
        targets, lights = {}, {}
        def register(table, key, component):
            # Instanced prefabs may repeat a marker outside the current bake.
            # Only a row that actually consumes the marker needs it to be unique.
            table[key] = component if table.get(key, component) is component else None

        for obj in compiler.docs.values():
            data = obj.data
            if obj.kind != "MonoBehaviour":
                continue
            if "scriptId" in data and "objectRenderer" in data:
                key = data["scriptId"]
                target = compiler.docs.get(local(data["objectRenderer"]))
                if target is not None and target.kind == "MeshRenderer":
                    register(targets, key, target)
                self.handled.add(id(obj))
            elif "lightGUID" in data and "sourceLight" in data:
                register(lights, data["lightGUID"], compiler.docs.get(local(data["sourceLight"])))
                self.handled.add(id(obj))
        for scenario in compiler.lightmap_scenarios:
            for variant in scenario["variants"]:
                obj, lighting = self.sources[variant["source"], variant["fileID"]]
                name = "lighting-" + sha256((scenario["source"]+"#"+scenario["fileID"]+"/"+variant["source"]+
                                              "#"+variant["fileID"]).encode()).hexdigest()[:16]
                if any(b.name == name for b in self.bakes):
                    raise ValueError("Duplicate lighting variant " + variant["name"])
                bake = Bake(name, variant, obj, lighting)
                first = not self.bakes
                self.bakes.append(bake)
                variant.update(level="assets:/" + ("scene" if first else name)+".azurelevel",
                               project=("project" if first else name)+".azureproject")
                scenario_environment(compiler, obj, lighting, variant)
                if lighting.get("lightProbes"):
                    grid, sampling = probe_grid(compiler, obj, lighting["lightProbes"], self.probes)
                    if grid:
                        variant.update(irradianceVolume=grid, sampling=sampling)
                for row in lighting.get("lightSourceDatas", []):
                    light = lights.get(row.get("lightUID"))
                    if light is None or light.kind != "Light":
                        compiler.project.warning(obj, row.get("lightUID", ""), "unresolved-scenario-light")
                        continue
                    tr = compiler.owners[local(light.data["m_GameObject"])]
                    bake.lights["node-"+tr+"-light-"+light.source_id] = row
                self.prepare_renderers(compiler, bake, targets)

    def prepare_renderers(self, compiler, bake, targets):
        v = bake.variant
        atlases = {t["index"]: t["asset"] for t in v["textures"]}
        if len(atlases) != len(v["textures"]):
            raise ValueError("Duplicate scenario atlas index")
        coverage = v["coverage"] = {"rows": len(v["rendererDatas"]), "inactive": 0, "bound": 0, "unresolved": 0}
        seen = set()
        for row in v["rendererDatas"]:
            index = row.get("lightmapIndex", -1)
            offset = row.get("lightmapScaleOffset", {})
            sx, sy, ox, oy = vector(offset, "xyzw", [1, 1, 0, 0])
            if index in (-1, -2, 65534, 65535) or sx == 0 or sy == 0:
                coverage["inactive"] += 1
                continue
            key = str(row.get("objectId", ""))
            renderer = targets.get(key, compiler.docs.get(key))
            if renderer is None or renderer.kind != "MeshRenderer":
                coverage["unresolved"] += 1
                # A name-only legacy inventory has no declared binding table.
                if targets or "lightmapsLight" in bake.lighting:
                    compiler.project.warning(bake.owner, key, "unresolved-scenario-renderer")
                continue
            if id(renderer) in seen:
                raise ValueError("Duplicate renderer in lighting scenario " + key)
            seen.add(id(renderer))
            if index not in atlases:
                coverage["unresolved"] += 1
                compiler.project.warning(bake.owner, key, "missing-scenario-atlas")
                continue
            self.renderers[id(renderer)].append((bake, row, atlases[index], [sx, sy, ox, 1-sy-oy]))

    def prepare_uvs(self, renderer, model):
        plans = self.renderers.get(id(renderer), ())
        if not plans:
            return False
        primitives = model.data["meshes"][0]["primitives"]
        batch = self.batch_transforms.get(id(renderer))
        has_uv1 = all("TEXCOORD_1" in p["attributes"] for p in primitives)
        if not has_uv1 and any("TEXCOORD_0" not in p["attributes"] for p in primitives):
            raise ValueError("Scenario lightmap requires texture coordinates on " + renderer.source_id)
        streams = [p["attributes"]["TEXCOORD_1" if has_uv1 else "TEXCOORD_0"] for p in primitives]
        generated = {}
        for _, row, _, st in plans:
            if has_uv1:
                if batch:
                    # Compose the inverse scene placement with this bake. The
                    # atlas packing may change independently of the geometry.
                    sx, sy = st[0]/batch[0], st[1]/batch[1]
                    st[:] = [sx, sy, st[2]-sx*batch[2], st[3]-sy*batch[3]]
                for index in set(streams):
                    uv = uv_stream(model, index)*np.asarray(st[:2], "<f4")+np.asarray(st[2:], "<f4")
                    if not np.isfinite(uv).all() or uv.min() < 0 or uv.max() > 1:
                        raise ValueError("Scenario lightmap UV outside atlas: " + row["objectId"])
                row["uvSource"] = "batch-remap" if batch else "uv1"
                self.coordinates[id(row)] = streams
            else:
                # Preserve UV0 for the surface. When a source lacks a secondary
                # stream, bake a separate clamp-sampled copy and declare its origin.
                # Never let clamping collapse a chart onto the atlas border.
                # Leave the base surface available to SH for this bake only.
                mapped = {i: uv_stream(model, i)*st[:2]+st[2:] for i in set(streams)}
                if any(not np.isfinite(uv).all() for uv in mapped.values()):
                    raise ValueError("Non-finite scenario UV")
                bounded = {i: np.clip(uv, 0, 1).astype("<f4") for i, uv in mapped.items()}
                if any(collapsed_chart(model.data, model.buffer, p, mapped[i], bounded[i])
                       for p, i in zip(primitives, streams)):
                    row["uvSource"] = "ambient-fallback"
                    continue
                coordinates = []
                for index in streams:
                    key = index, tuple(st)
                    if key not in generated:
                        generated[key] = model.accessor(bounded[index], "VEC2")
                    coordinates.append(generated[key])
                st[:] = [1, 1, 0, 0]
                row["uvSource"] = "uv0-clamp"
                self.coordinates[id(row)] = coordinates
        return True

    def publish(self, compiler, key, renderer, model):
        # Called after geometry and morph bindings are final. The standard
        # level and the alternatives use the same vertex buffers and color maps.
        resource = "mesh-"+key
        plans = self.renderers.get(id(renderer), ())
        complete = bool(plans) and len(plans) == len(self.bakes) and all(
            id(row) in self.coordinates for _, row, _, _ in plans)
        for i, (bake, row, texture, st) in enumerate(plans):
            if row["uvSource"] == "ambient-fallback":
                coverage = bake.variant["coverage"]
                coverage["ambientFallback"] = coverage.get("ambientFallback", 0) + 1
                row["node"] = resource
                continue
            filename = resource+("" if complete and i == 0 else "-"+bake.name)+".gltf"
            document = deepcopy(model.data)
            apply_atlas(document, texture, st, self.coordinates[id(row)])
            write_json(compiler.output/filename, document)
            row["node"] = resource
            bake.models[resource] = "assets:/"+filename
            bake.variant["coverage"]["bound"] += 1
        return complete

    def levels(self, compiler, level, normalize_sky):
        result = []
        for bake in self.bakes:
            v = bake.variant
            coverage = v["coverage"]
            count = (coverage["rows"] - coverage["inactive"] - coverage["bound"]
                     - coverage["unresolved"] - coverage.get("ambientFallback", 0))
            if count:
                coverage["unresolved"] += count
                compiler.project.warning(bake.owner, "rendererDatas", "scenario-renderer-missing-geometry")
            settings = dict(level["renderSettings"])
            environment = bake.lighting.get("environmentSettings", {})
            if environment.get("skyColor"):
                sky, intensity = normalize_sky(vector(environment["skyColor"], "rgb"),
                                               environment.get("intensityMultiplier", 1))
                settings.update(skyMode=2, skyColor=sky, skyIntensity=intensity)
            authored_lighting = scenario_lighting(compiler, v.get("name", ""))
            if authored_lighting:
                v["lightingScenario"] = authored_lighting
                sky = authored_lighting.get("sky", {})
                if "color" in sky:
                    normalized, intensity = normalize_sky(sky["color"], sky.get("intensity", 1))
                    settings.update(skyMode=2, skyColor=normalized, skyIntensity=intensity)
            lights = deepcopy(level["lights"])
            for light in lights:
                row = bake.lights.get(light["id"])
                if row:
                    if row.get("color"):
                        light["color"] = vector(row["color"], "rgb")
                    light["intensity"] = float(row.get("intensity", light["intensity"]))
                    light["radius"] = float(row.get("range", light["radius"]))
            resources = [dict(r, asset=bake.models.get(r["id"], r["asset"])) for r in level["resources"]]
            # Variant visibility belongs to each loadable level.  Keep the
            # shared geometry resources, but copy node records before applying
            # a scenario selection so later variants cannot mutate earlier
            # documents through the shallow level dictionary.
            doc = dict(level, resources=resources, lights=lights, renderSettings=settings,
                       nodes=deepcopy(level["nodes"]))
            if authored_lighting:
                doc["lightingScenario"] = authored_lighting
            apply_variants(doc, compiler.variant_sets, v.get("name"))
            if "irradianceVolume" in v:
                doc["irradianceVolume"] = v["irradianceVolume"]
            result.append((v["level"], v["project"], doc, v.get("renderEnvironment")))
        return result or [("assets:/scene.azurelevel", "project.azureproject", level, None)]
