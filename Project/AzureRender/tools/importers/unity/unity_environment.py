"""Scene environment import. Preserve the authored data behind partial bindings."""
import io
import json
import struct
from hashlib import sha256

import numpy as np
from PIL import Image

from unity_beautify import BeautifyStack
from unity_mesh import position, rotation, vector
from unity_probes import irradiance
from unity_reflections import CUBEMAPS, PROBE_IDS, probe_binding, probe_field, probe_texture, reflection_sources
from unity_source import local
from unity_volume_types import volume_type
from unity_spatial import attach, bounds


def native_number(value):
    """Convert Unity's scalar YAML strings to runtime numeric values."""
    if not isinstance(value, str):
        return value
    text = value.strip()
    try:
        if text and all(character not in text.lower() for character in ('.', 'e')):
            return int(text)
        return float(text)
    except ValueError:
        return value


def setting(data, key):
    field = data.get(key)
    if isinstance(field, dict) and field.get("m_OverrideState", "1") != "0":
        return field.get("m_Value")
    return None


def resource(compiler, ref):
    path = compiler.project.resolve(ref)
    return resource_path(compiler, path)


def resource_path(compiler, path):
    return publish_resource(compiler, compiler.project.read(path), path.suffix.lower())


def publish_resource(compiler, raw, extension):
    name = "environment-" + sha256(raw).hexdigest()[:20] + extension
    destination = compiler.output/name
    if not destination.exists():
        destination.write_bytes(raw)
    return "assets:/" + name, raw


def grading_lut(compiler, ref):
    path = compiler.project.resolve(ref)
    raw = compiler.project.read(path)
    with Image.open(io.BytesIO(raw)) as image:
        n = image.height
        if not 2 <= n <= 64 or image.width != n*n:
            raise ValueError("Volume color lookup requires a horizontal RGB cube strip")
        pixels = np.asarray(image.convert("RGBA"), dtype="<f4")[::-1].copy()/255
    fingerprint = sha256(raw).hexdigest()
    metadata = {"schemaVersion": 1, "dimension": n, "width": n*n, "height": n, "channels": 4,
                "inputDomain": "linear", "outputDomain": "linear", "layout": "strip-rgb", "precision": "float32-le",
                "source": {"generator": "azure.unity", "generatorVersion": 1, "inputFingerprint": fingerprint, "evidence": 0}}
    header = json.dumps(metadata, separators=(",", ":")).encode()
    payload = b"AZLUT001" + struct.pack("<I",len(header)) + header + pixels.astype("<f4").tobytes()
    name = "grade-" + sha256(payload).hexdigest()[:20] + ".azlut"
    (compiler.output/name).write_bytes(payload)
    return {"schemaVersion": 1, "asset": "assets:/"+name, "exposureMultiplier": 1}


def write_trackballs(compiler, trackballs, owners, settings):
    if not trackballs:
        return
    prepared = {}
    for key, raw in trackballs.items():
        rgb = np.clip(raw[:3], 0, 1)
        if not np.array_equal(rgb, raw[:3]):
            compiler.project.warning(owners[key], key, "trackball-RGB-outside-normalized-range")
        rgb = np.where(rgb <= .04045, rgb/12.92, ((rgb+.055)/1.055)**2.4)
        luminance = np.dot(rgb, [.2126729, .7151522, .0721750])
        scale = .15 if key == "lift" else .8
        prepared[key] = (rgb-luminance)*scale + raw[3] + (0 if key == "lift" else 1)
    def bounded(value, lo, hi, key):
        output = np.clip(value, lo, hi)
        if np.any(np.abs(value-output) > 1e-6):
            compiler.project.warning(owners.get(key, next(iter(owners.values()))), key, "trackball-native-range-clamped")
        return output
    lift = bounded(prepared.get("lift", np.zeros(3)), -1, 1, "lift")
    gamma = bounded(prepared.get("gamma", np.ones(3)), .2, 4, "gamma")
    # Native lift also scales the input. Compensate its slope with the preceding tint.
    gain = prepared.get("gain", np.ones(3))
    denominator = 1 - lift
    if np.any((denominator < 1e-7) & (np.abs(gain) > 1e-7)):
        compiler.project.warning(owners["lift"], "lift", "unit-lift-cannot-preserve-gain-slope")
    tint = np.divide(gain, denominator, out=np.zeros(3), where=denominator >= 1e-7)
    tint *= np.asarray(settings.get("tint", [1,1,1]))
    settings.update(gradeLift=lift.tolist(), gradeGamma=gamma.tolist(),
                    tint=bounded(tint, 0, 2, "gain").tolist())


def compile_volumes(compiler, volumes, *, camera=None):
    base_balls, base_owners = {}, {}
    base_beautify = BeautifyStack()
    runtime_priority = None
    defaults = {"bloomStrength": 0, "bloomThreshold": 1, "contrast": 1, "saturation": 1, "bloomScatter": .7,
                "bloomSoftKnee": .5, "exposure": 0, "vignetteStrength": 0}
    for volume in sorted(volumes, key=lambda o: float(o.data.get("priority",o.data.get("m_Priority",0)))):
        data = volume.data
        profile_ref = data.get("sharedProfile",data.get("m_SharedProfile",{}))
        if local(profile_ref) == "0":
            compiler.project.warning(volume,"sharedProfile","unassigned-volume-profile")
            continue
        path = compiler.project.resolve(profile_ref) if profile_ref.get("guid") else volume.path
        docs = compiler.project.objects(path)
        profile = docs[local(profile_ref)]
        if volume_type(compiler.project, profile) != "VolumeProfile":
            compiler.project.warning(profile, "m_Script", "unresolved-volume-profile-type")
            continue
        global_volume = data.get("isGlobal",data.get("m_IsGlobal","1")) == "1"
        weight = float(data.get("weight",data.get("m_Weight",1)))
        if not 0 <= weight <= 1:
            raise ValueError("Volume weight is outside zero to one")
        record = {"type":"Volume","source":compiler.project.relative(path),"fileID":profile.source_id,
                  "weight":weight,"global":global_volume,"effects":[]}
        shape = {}
        if not global_volume:
            owner = compiler.owners[local(data["m_GameObject"])]
            shape = bounds(compiler, volume, transform_matrix(compiler, owner))
            if shape is not None and weight and runtime_priority is None:
                runtime_priority = 0
        # Flatten global defaults up to the first spatial layer. Later global
        # overrides stay in the stack to preserve priority across the boundary.
        runtime = runtime_priority is not None and shape is not None and weight > 0
        settings = {} if runtime else compiler.settings
        beautify = BeautifyStack() if runtime else base_beautify
        trackballs, trackball_owners = ({}, {}) if runtime else (base_balls, base_owners)
        axes = set()
        if runtime:
            weight = 1.
        for ref in profile.data.get("components",profile.data.get("m_Components",[])):
            effect_docs = compiler.project.objects(compiler.project.resolve(ref)) if ref.get("guid") else docs
            effect = effect_docs[local(ref)]
            kind = volume_type(compiler.project, effect)
            if kind is None:
                compiler.project.warning(effect, "m_Script", "unresolved-volume-effect-type")
                record["effects"].append({"type": "Unresolved", "fileID": effect.source_id})
                continue
            params = {key:setting(effect.data,key) for key,v in effect.data.items()
                      if isinstance(v,dict) and "m_Value" in v and setting(effect.data,key) is not None}
            record["effects"].append({
                "type": kind, "source": compiler.project.relative(effect.path), "fileID": effect.source_id,
                "active": effect.data.get("active", "1") != "0", "overrides": params,
                "parameters": {k: v for k, v in effect.data.items() if isinstance(v, dict) and "m_Value" in v},
            })
            if shape is None or not weight or effect.data.get("active","1") == "0":
                continue
            if kind == "Beautify":
                beautify.push(effect, params, weight)
                continue
            if kind == "ColorLookup" and local(params.get("texture")) != "0" and "contribution" not in params:
                settings.setdefault("lutContribution", weight)
            for key,value in params.items():
                target = {("Bloom","intensity"):"bloomStrength",("Bloom","threshold"):"bloomThreshold",
                          ("Bloom","scatter"):"bloomScatter",("Bloom","softKnee"):"bloomSoftKnee",
                          ("ColorAdjustments","postExposure"):"exposure",("Vignette","intensity"):"vignetteStrength",
                          ("ColorAdjustments","saturation"):"saturation",("ColorAdjustments","contrast"):"contrast"}.get((kind,key))
                if target:
                    start = settings.get(target,defaults[target])
                    end = 1+float(value)/100 if target in ("saturation","contrast") else float(value)
                    settings[target] = start+(end-start)*weight
                    if target == "bloomStrength":
                        settings["bloomEnabled"] = settings[target] > 0
                elif kind == "WhiteBalance" and key in ("temperature", "tint"):
                    wb = settings.setdefault("whiteBalance", [0, 0])
                    axis = 0 if key == "temperature" else 1
                    axes.add(axis)
                    wb[axis] += (float(value)-wb[axis])*weight
                elif kind == "LiftGammaGain" and key in ("lift", "gamma", "gain"):
                    raw = np.array(vector(value, "xyzw", [1,1,1,0]))
                    if not np.isfinite(raw).all():
                        raise ValueError("Nonfinite Volume trackball")
                    previous = trackballs.get(key, np.array([1,1,1,0]))
                    trackballs[key] = previous + (raw-previous)*weight
                    trackball_owners[key] = effect
                elif kind == "Tonemapping" and key == "mode" and int(value) in (0,1,2):
                    settings["toneMapping"] = int(value) != 0
                    if int(value):
                        settings["toneCurve"] = "aces" if int(value)==2 else "neutral"
                elif kind == "ChromaticAberration" and key == "intensity":
                    amount = float(value)*.05
                    current = settings.get("lensDispersion", [0,0])
                    settings["lensDispersion"] = [current[0]+(amount-current[0])*weight,
                                                   current[1]+(-amount-current[1])*weight]
                elif kind == "ColorLookup" and key in ("texture","contribution"):
                    if key == "texture" and local(value) != "0":
                        if "gradeLut" in settings:
                            compiler.project.warning(effect,key,"overlapping-LUT-requires-volume-composition")
                        settings["gradeLut"] = grading_lut(compiler,value)
                    if key == "contribution":
                        end = float(value)
                        if not 0 <= end <= 1:
                            raise ValueError("Volume color lookup contribution is outside zero to one")
                        start = settings.get("lutContribution", 0)
                        settings["lutContribution"] = start + (end - start) * weight
                else:
                    compiler.project.warning(effect,key,"unmapped-volume-parameter")
        if runtime:
            beautify.apply(compiler, settings)
            write_trackballs(compiler, trackballs, trackball_owners, settings)
            attach(compiler, volume, runtime_priority, record, settings, shape, axes, trackballs)
            runtime_priority += 1
        compiler.environment.append(record)
    base_beautify.apply(compiler, compiler.settings)
    write_trackballs(compiler, base_balls, base_owners, compiler.settings)
    stack = base_beautify.values
    if (camera and runtime_priority is None and stack and not stack.get("disabled")
            and stack.get("tonemap", "Linear") == "Linear"):
        from unity_urp_display import bind_scene_grade
        camera["contrastBeforeGrade"] = bind_scene_grade(compiler.settings, camera,
                                                         base_beautify.scene_tint(compiler.project))
    return base_beautify


def transform_matrix(compiler,key):
    chain=[]
    while key!="0":
        tr=compiler.transforms[key].data
        chain.append(tr)
        key=local(tr.get("m_Father"))
    world=np.eye(4)
    for tr in reversed(chain):
        x,y,z,w=rotation(tr.get("m_LocalRotation",{}))
        basis=np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],
                        [2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],
                        [2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
        m=np.eye(4)
        m[:3,:3]=basis@np.diag(vector(tr.get("m_LocalScale",{}),"xyz",[1,1,1]))
        m[:3,3]=position(tr.get("m_LocalPosition",{}))
        world=world@m
    return world


def renderer_table(compiler, obj, record):
    rows = obj.data.get("m_LightmappedRendererData", [])
    ids = obj.data.get("m_LightmappedRendererDataIDs", [])
    if len(rows) != len(ids):
        raise ValueError("Baked renderer records and identities differ in length")
    if compiler.scenarios.has_renderer_tables:
        for row, identity in zip(rows, ids):
            compiler.scenarios.remember_batch(compiler, identity, row)
    if not compiler.lightmaps and compiler.scenarios.has_renderer_tables:
        # A table without its own atlases describes another bake. Scenario
        # object IDs and transforms are paired with the atlases from that bake.
        record["rendererTable"] = {"rows": len(rows), "authority": "scenario"}
        return
    applied = 0
    for row,identity in zip(rows,ids):
        index = int(row.get("lightmapIndex",-1))
        if index in (-1,-2,65534,65535):
            continue
        if index not in compiler.lightmaps:
            compiler.project.warning(obj, "lightmapIndex", "renderer-table-atlas-missing")
            continue
        part = str(identity.get("targetObject","0"))
        instance = str(identity.get("targetPrefab","0"))
        renderer = compiler.docs.get(part if instance=="0" else instance+"-"+part)
        if renderer is None or renderer.kind != "MeshRenderer":
            compiler.project.warning(obj, "targetObject", "unresolved-baked-renderer-identity")
            continue
        if local(row.get("uvMesh")) != "0":
            compiler.project.warning(obj, "uvMesh", "baked-UV-mesh-override-requires-remapping")
            continue
        renderer.data["m_LightmapIndex"] = str(index)
        renderer.data["m_LightmapTilingOffset"] = row.get("lightmapST", {"x":1,"y":1,"z":0,"w":0})
        applied += 1
    record["rendererTable"] = {"rows":len(rows),"applied":applied}


def environment(compiler, active):
    project = compiler.project
    level = {}
    volumes = []
    probes, probe_tables = {}, []
    renderer_tables = []
    visited = set()
    scenario_seen = set()
    lightmap_files = None

    def scenario_textures(lightmap_name, lighting):
        from unity_material import texture_source
        nonlocal lightmap_files
        if "lightmapsLight" in lighting:
            result = []
            for index, ref in enumerate(lighting["lightmapsLight"]):
                if local(ref) == "0":
                    continue
                path = project.resolve(ref)
                raw = texture_source(project, ref)
                with Image.open(io.BytesIO(raw)) as image:
                    if image.format != "PNG" or image.mode not in ("RGB", "RGBA"):
                        raise ValueError("Expected a linear RGB scenario atlas " + project.relative(path))
                uri, _ = publish_resource(compiler, raw, ".png")
                result.append({"name": path.stem, "asset": uri, "index": index})
            return result
        if not lightmap_name:
            return []
        if lightmap_files is None:
            lightmap_files = sorted(project.paths.values())
        prefix = "lightmaplight_" + str(lightmap_name).lower() + "_"
        rows = []
        for path in lightmap_files:
            stem = path.stem.lower()
            if stem.startswith(prefix) and stem[len(prefix):].isdigit():
                uri, _ = resource_path(compiler, path)
                rows.append((int(stem[len(prefix):]), stem, uri))
        return [{"name": stem, "asset": uri, "index": i} for i, stem, uri in sorted(rows)]

    def scenario_variant(obj):
        data = obj.data
        lighting = data.get("sceneLightingData", data.get("m_SceneLightingData", {}))
        if not isinstance(lighting, dict) or not lighting:
            return None
        name = lighting.get("lightmapName", data.get("dataName", data.get("m_Name", obj.source_id)))
        rows = []
        for row in lighting.get("rendererDatas", lighting.get("m_RendererDatas", [])):
            if not isinstance(row, dict):
                continue
            record = {"objectId": row["objectId"]} if "objectId" in row else {}
            if "lightmapIndex" in row:
                record["lightmapIndex"] = native_number(row["lightmapIndex"])
            if "lightmapScaleOffset" in row:
                offset = row["lightmapScaleOffset"]
                if isinstance(offset, dict):
                    record["lightmapScaleOffset"] = {
                        axis: native_number(offset[axis]) for axis in ("x", "y", "z", "w") if axis in offset}
                else:
                    record["lightmapScaleOffset"] = offset
            rows.append(record)
        variant = {"name": str(name), "source": project.relative(obj.path), "fileID": obj.source_id,
                   "textures": scenario_textures(name, lighting), "rendererDatas": rows}
        compiler.scenarios.remember(variant, obj, lighting)
        return variant

    def collect_scenario(obj):
        identity = (obj.path, obj.source_id)
        if identity in scenario_seen:
            return None
        scenario_seen.add(identity)
        data = obj.data
        variants = []
        blendable = data.get("blendableLightmaps", data.get("m_BlendableLightmaps", []))
        for row in blendable:
            if not isinstance(row, dict):
                continue
            ref = row.get("lightingData", row.get("m_LightingData", {}))
            if not isinstance(ref, dict) or local(ref) == "0":
                continue
            path = project.resolve(ref) if ref.get("guid") else obj.path
            child = project.objects(path).get(local(ref))
            if child is None:
                project.warning(obj, "blendableLightmaps", "unresolved-lightmap-scenario-variant")
                continue
            variant = scenario_variant(child)
            if variant is not None:
                blending_range = row.get("lightmapBlendingRange")
                if isinstance(blending_range, dict):
                    blending_range = {axis: native_number(blending_range[axis])
                                      for axis in ("x", "y") if axis in blending_range}
                variant.update(blendingIndex=native_number(row.get("blendingIndex")),
                               startValue=native_number(row.get("startValue")),
                               lightmapBlendingRange=blending_range)
                variants.append(variant)
        direct = scenario_variant(obj)
        if direct is not None and not variants:
            variants.append(direct)
        if not variants:
            project.warning(obj, "blendableLightmaps", "empty-lightmap-scenario")
            return None
        result = {"type": "LightmapScenario", "source": project.relative(obj.path), "fileID": obj.source_id,
                  "name": data.get("scenarioName", data.get("m_Name", obj.source_id)), "variants": variants}
        compiler.lightmap_scenarios.append(result)
        return result

    def collect_lightmap_scenario_refs(obj, record):
        refs = []
        for field in ("sceneLightmapScenarios", "sceneLightmapDatas", "availableScenarios"):
            rows = obj.data.get(field, [])
            if isinstance(rows, dict):
                rows = [rows]
            refs.extend(row for row in rows if isinstance(row, dict))
        scenario_names = []
        for ref in refs:
            if local(ref) == "0":
                continue
            path = project.resolve(ref) if ref.get("guid") else obj.path
            child = project.objects(path).get(local(ref))
            if child is None:
                project.warning(obj, "sceneLightmapScenarios", "unresolved-lightmap-scenario")
                continue
            result = collect_scenario(child)
            if result is not None:
                scenario_names.append(result["name"])
        if scenario_names:
            record["scenarios"] = scenario_names
            level["lightmapScenarios"] = compiler.lightmap_scenarios

    def inspect(obj):
        identity=(obj.path,obj.source_id)
        if identity in visited:
            return
        visited.add(identity)
        data=obj.data
        record={"type":obj.kind,"source":project.relative(obj.path),"fileID":obj.source_id}
        if obj.kind=="LightProbes":
            compiler.scenarios.probes = obj
            entry,record["sampling"]=irradiance(compiler,obj)
            if entry: level["irradianceVolume"]=entry
        else:
            record["settings"]={key:value for key,value in data.items() if key not in ("m_Lightmaps","m_LightProbes")}
            if obj.kind == "LightmapSettings" or "sceneLightmapScenarios" in data or "sceneLightmapDatas" in data:
                collect_lightmap_scenario_refs(obj, record)
            for key in ("m_LightingSettings","m_LightingDataAsset","m_LightProbes"):
                ref=data.get(key,{})
                if isinstance(ref,dict) and local(ref)!="0":
                    path=project.resolve(ref) if ref.get("guid") else obj.path
                    child=project.objects(path)[local(ref)]
                    inspect(child)
            for index,entry in enumerate(data.get("m_Lightmaps",[])):
                binding={}
                for key,ref in entry.items():
                    if isinstance(ref,dict) and "guid" in ref and local(ref)!="0":
                        uri,_=resource(compiler,ref)
                        binding[key]=uri
                record.setdefault("lightmaps",[]).append({"index":index,"textures":binding})
                color = next((entry[k] for k in ("m_Lightmap","m_LightmapColor","lightmapColor") if k in entry), None)
                if color and local(color) != "0":
                    compiler.lightmaps[index] = color
                for key in ("m_DirLightmap","m_ShadowMask"):
                    if key in binding:
                        project.warning(obj,key,"directional-or-shadow-atlas-recorded-only")
            if obj.kind == "LightingDataAsset":
                renderer_tables.append((obj, record))
                if data.get(CUBEMAPS) or data.get(PROBE_IDS):
                    probe_tables.append((obj,record))
        compiler.environment.append(record)
    types={"LightmapSettings","LightingSettings","LightingDataAsset","LightProbeGroup","LightProbes"}
    for key, obj in compiler.docs.items():
        if obj.kind == "ReflectionProbe":
            # Prefab instances share a source fileID, but have distinct expanded keys.
            probes[key] = {"type": obj.kind, "source": project.relative(obj.path),
                           "fileID": obj.source_id, "probeID": key}
            compiler.environment.append(probes[key])
        elif obj.kind in types or (obj.kind == "MonoBehaviour" and
                                   ("sceneLightmapScenarios" in obj.data or "sceneLightmapDatas" in obj.data)):
            inspect(obj)
        elif obj.kind == "MonoBehaviour" and (
                "blendableLightmaps" in obj.data or "m_BlendableLightmaps" in obj.data):
            scenario = collect_scenario(obj)
            if scenario is not None:
                level["lightmapScenarios"] = compiler.lightmap_scenarios
                compiler.environment.append({"type": obj.kind, "source": project.relative(obj.path),
                                             "fileID": obj.source_id, "lightmapScenario": scenario})
        elif obj.kind == "MonoBehaviour" and "lightingScenario" in obj.data:
            ref = obj.data.get("lightingScenario", {})
            if isinstance(ref, dict) and local(ref) != "0":
                path = project.resolve(ref) if ref.get("guid") else obj.path
                child = project.objects(path).get(local(ref))
                if child is None:
                    project.warning(obj, "lightingScenario", "unresolved-lightmap-scenario")
                else:
                    scenario = collect_scenario(child)
                    if scenario is not None:
                        level["lightmapScenarios"] = compiler.lightmap_scenarios
                        compiler.environment.append({"type": obj.kind, "source": project.relative(obj.path),
                                                     "fileID": obj.source_id, "lightmapScenario": scenario})
        elif obj.kind=="MonoBehaviour" and ("sharedProfile" in obj.data or "m_SharedProfile" in obj.data):
            tr=compiler.owners.get(local(obj.data.get("m_GameObject")))
            if tr in active and active[tr] and obj.data.get("m_Enabled","1")!="0":
                if volume_type(project, obj) == "Volume":
                    volumes.append(obj)
                else:
                    project.warning(obj, "m_Script", "unresolved-volume-component-type")
    sources = reflection_sources(compiler, probes, probe_tables)
    enabled = []
    for key in sorted(sources):
        source = sources[key]
        obj, record = compiler.docs[key], probes[key]
        uri = probe_texture(compiler, source.owner, source.ref, source.field, record)
        if uri:
            tr = compiler.owners[local(obj.data["m_GameObject"])]
            binding = probe_binding(project, obj, transform_matrix(compiler, tr), uri)
            record["binding"] = binding
            if source.table is not None:
                source.table["applied"] += 1
            if active[tr] and obj.data.get("m_Enabled", "1") != "0":
                enabled.append((obj, record))
    if compiler.lightmap_scenarios:
        # A scene can list both the scenario controller and its four direct
        # blendable assets. Keep the controller record when it already covers
        # the complete variant set.
        records = list(compiler.lightmap_scenarios)
        keep = []
        for candidate in records:
            names = {(v["source"], v["fileID"]) for v in candidate["variants"]}
            covered = any(candidate is not other and names < {(v["source"], v["fileID"]) for v in other["variants"]}
                          for other in records)
            if not covered:
                keep.append(candidate)
        compiler.lightmap_scenarios[:] = keep
        level["lightmapScenarios"] = compiler.lightmap_scenarios
    compiler.scenarios.prepare(compiler)
    for obj, record in renderer_tables:
        renderer_table(compiler, obj, record)
    if len(enabled) == 1:
        level["reflectionProbe"] = enabled[0][1]["binding"]
    elif enabled:
        level["reflectionProbe"] = probe_field(compiler, enabled)
    compile_volumes(compiler,volumes)
    return level
