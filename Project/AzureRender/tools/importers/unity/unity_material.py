"""Map Unity material properties onto glTF and Azure material profiles."""
import base64
import io
import json
import math
import struct
import uuid
from copy import deepcopy
from hashlib import sha256

from PIL import Image, ImageOps

import unity_liltoon as liltoon
import unity_stylized_toon as stylized
from unity_environment_surface import surface as environment_surface
from unity_mesh import Model, vector
from unity_source import external, local, write_json
from unity_stencil import bind_stencil
from unity_texture_sampling import image_key, source_sampling


def image_bytes(image):
    out = io.BytesIO()
    image.save(out, format="PNG")
    return out.getvalue()


def texture(model, data, mime, sampling=None):
    images = model.data.setdefault("images", [])
    textures = model.data.setdefault("textures", [])
    if sampling:
        if not hasattr(model, "unity_sampling"):
            model.unity_sampling = {}
        model.unity_sampling[len(images)] = sampling
    images.append({"uri": "data:" + mime + ";base64," + base64.b64encode(data).decode("ascii")})
    textures.append({"source": len(images)-1})
    return len(textures)-1


def texture_source(project, reference):
    path = project.resolve(reference)
    if path.suffix.lower() != ".asset":
        return project.read(path)
    obj = external(project, reference, "Texture2D")
    data = obj.data
    width, height = int(data["m_Width"]), int(data["m_Height"])
    if not 0 < width <= 16384 or not 0 < height <= 16384:
        raise ValueError("Invalid Texture2D dimensions")
    fmt = int(data["m_TextureFormat"])
    modes = {3: ("RGB", "RGB"), 4: ("RGBA", "RGBA"), 5: ("RGBA", "ARGB"), 14: ("RGBA", "BGRA")}
    if fmt not in modes:
        raise ValueError(f"Unsupported Texture2D pixel format {fmt} in {project.relative(path)}")
    mode, raw_mode = modes[fmt]
    raw = bytes.fromhex(data.get("_typelessdata", ""))
    if len(raw) < width * height * len(mode):
        raise ValueError("Inline Texture2D is truncated or uses an external stream")
    image = Image.frombytes(mode, (width, height), raw, "raw", raw_mode, 0, -1)
    return image_bytes(image)


def _image_payload(raw, image):
    if image.format in ("PNG", "JPEG"):
        return raw, "image/png" if image.format == "PNG" else "image/jpeg"
    return image_bytes(image.convert("RGBA")), "image/png"


def compile_material(project, model, obj, report, reference=None):
    data = obj.data
    shader = data.get("m_Shader", {})
    saved = data.get("m_SavedProperties", {})
    profiles = getattr(project, "material_profiles", None)
    profile, match = None, None
    sources = {}
    toon = liltoon.material_source(project, obj)
    if profiles and not toon:
        from unity_material_profiles import match_profile, mapped_properties
        profile, match = match_profile(profiles, reference or project.reference(obj), shader)

    def add_image(ref):
        raw = texture_source(project, ref)
        with Image.open(io.BytesIO(raw)) as image:
            return texture(model, *_image_payload(raw, image), sampling=source_sampling(project, ref))

    if not toon and not match:
        surface = environment_surface(project, obj, add_image, report)
        if surface:
            mats = model.data.setdefault("materials", [])
            mats.append(surface)
            return len(mats) - 1
    if toon:
        try:
            record = liltoon.extract(project, toon, add_image)
            props = liltoon.surface_properties(toon)
        except ValueError as error:
            raise ValueError(f"{project.relative(obj.path)}#{obj.source_id}: {error}") from error
        profile = {"schemaVersion": 2, "class": "generic"}
    elif match:
        try:
            props, sources = mapped_properties(saved, match["aliases"])
        except ValueError as error:
            raise ValueError(f"{project.relative(obj.path)}#{obj.source_id}: {error}") from error
    else:
        profile = {"schemaVersion": 2, "class": "generic"}
        # The runtime consumes standard PBR fields while the remaining values
        # are carried in the neutral unityImportProperties extension below.
        if local(shader) != "0" and shader.get("guid") not in (None, "0000000000000000f000000000000000"):
            project.warning(obj, "m_Shader", "custom-shader-uses-property-mapping")
        props = {}
        for group in ("m_TexEnvs", "m_Floats", "m_Ints", "m_Colors"):
            for item in saved.get(group, []):
                props.update(item)
    mapped = {}
    unsupported = {}
    transforms = {}
    active = data.get("m_ValidKeywords", [])
    legacy = data.get("m_ShaderKeywords", "")

    def keyword_list(value):
        return value.split() if isinstance(value, str) else list(value or [])

    keywords = sorted(set(keyword_list(active) + keyword_list(legacy)))

    def original(key):
        if not sources or key in props:
            return sources.get(key, key)
        name, dot, suffix = key.partition(".")
        return sources.get(name, name) + dot + suffix

    def reject(key, reason):
        unsupported[key] = reason
        project.warning(obj, original(key), reason)

    if match:
        for missing in sorted(match["aliases"].keys() - set(sources.values())):
            reject(missing, "missing-profile-property")

    def use(key, target, fallback):
        if key in props:
            mapped[key] = target
            return props[key]
        return fallback

    def selected(keys):
        return next((key for key in keys if key in props), keys[0])

    name = data.get("m_Name", "Material")
    color = use(selected(("_BaseColor", "_Color")), "baseColorFactor", {})
    pbr = {"baseColorFactor": vector(color, "rgba", [1]*4)}
    if match and "baseColorTint" in match:
        for channel, scale in enumerate(match["baseColorTint"]):
            pbr["baseColorFactor"][channel] *= scale
    reflection = float(use("_UseReflection", "reflectionEnabled", 1))
    if reflection not in (0, 1):
        raise ValueError("Expected binary _UseReflection on " + name)
    if reflection:
        smooth = use(selected(("_Smoothness", "_Glossiness")), "roughnessFactor", 0.5)
        pbr.update(metallicFactor=float(use("_Metallic", "metallicFactor", 0)), roughnessFactor=1 - float(smooth))
    else:
        # The generic fallback still has its dielectric lobe. Drop dormant mirror settings.
        pbr.update(metallicFactor=0, roughnessFactor=1)
        for key in ("_Metallic", "_Smoothness", "_Glossiness", "_GlossMapScale", "_MetallicGlossMap"):
            if key in props:
                mapped[key] = "disabled-reflection"
    mat = {"name": name, "pbrMetallicRoughness": pbr,
           "extras": {"azureRenderMaterial": profile},
           "doubleSided": float(use("_Cull", "doubleSided", 2)) == 0}
    mode = float(use("_Mode", "alphaMode", 0))
    transparent = float(use("_Surface", "alphaMode", 0)) == 1 or mode in (2, 3)
    clip = float(use("_AlphaClip", "alphaMode", 0)) > 0 or mode == 1
    if "_Cull" in props and float(props["_Cull"]) not in (0, 2):
        del mapped["_Cull"]
        reject("_Cull", "unsupported-culling-mode")
    cutoff = float(use(selected(("_Cutoff", "_AlphaCutoff")), "alphaCutoff", .5))
    if toon:
        if reference and reference.get("guid"):
            record["material"] = {"guid": reference["guid"].lower(), "fileID": local(reference),
                                  "source": project.relative(obj.path)}
        mat["extras"]["unityLilToon"] = record
    else:
        if "_ALPHATEST_ON" in keywords:
            clip = True
        transparent = transparent or bool(
            {"_SURFACE_TYPE_TRANSPARENT", "_ALPHABLEND_ON", "_ALPHAPREMULTIPLY_ON"}.intersection(keywords))
    # A custom transparent pass can serialize an inactive URP _Surface value.
    pass_blend = ("_TransparentMode" in props and not clip and not transparent
                  and pbr["baseColorFactor"][3] < 1 and float(props.get("_DstBlend", 0)) == 10
                  and float(props.get("_SrcBlend", 0)) in (1, 5))
    if pass_blend:
        transparent = True
        for key in ("_SrcBlend", "_DstBlend", "_TransparentMode"):
            mapped[key] = "alphaMode"
    mat["alphaMode"] = "MASK" if clip else "BLEND" if transparent else "OPAQUE"
    if transparent and clip:
        reject("alphaMode", "simultaneous-clip-and-blend-approximated-as-mask")
    if "_Blend" in props:
        if float(props["_Blend"]) == 0:
            mapped["_Blend"] = "alpha-blend"
        else:
            reject("_Blend", "custom-blend-factors-unsupported")
    if mode == 3 or "_ALPHAPREMULTIPLY_ON" in keywords or (pass_blend and float(props["_SrcBlend"]) == 1):
        reject("alphaBlend", "premultiplied-blending-approximated")
    if clip:
        mat["alphaCutoff"] = cutoff
    emission = float(use("_UseEmission", "emissionEnabled", 1))
    if emission not in (0, 1):
        raise ValueError("Expected binary _UseEmission on " + name)
    if not emission:
        for key in ("_EmissionColor", "_EmissionMap"):
            if key in props:
                mapped[key] = "disabled-emission"
    elif "_EmissionColor" in props:
        rgb = vector(use("_EmissionColor", "emissiveFactor", {}), "rgb")
        if match and "emissionScale" in match:
            rgb = [c * match["emissionScale"] for c in rgb]
        strength = max(1, *rgb)
        mat["emissiveFactor"] = [max(0, c)/strength for c in rgb]
        if strength > 1:
            mat["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": strength}}
    slots = [("_BaseMap", "baseColorTexture"), ("_MainTex", "baseColorTexture"),
             ("_BumpMap", "normalTexture"), ("_EmissionMap", "emissiveTexture"),
             ("_MaskMap", "metallicRoughnessTexture"), ("_MetallicGlossMap", "metallicRoughnessTexture"),
             ("_OcclusionMap", "occlusionTexture"), ("_NormalMap", "normalTexture"),
             ("_Ramp", "diffuseRamp"), ("_RampTex", "diffuseRamp"), ("_RampMap", "diffuseRamp"),
             ("_ShadowColorLut", "shadowColorLut")]
    if not reflection:
        slots = [slot for slot in slots if slot[1] != "metallicRoughnessTexture"]
        slots.append(("_MaskMap", "occlusionTexture"))
    seen = set()
    for key, target in slots:
        if key not in props or (key == "_EmissionMap" and not emission):
            continue
        env = props[key]
        ref = env.get("m_Texture", {})
        if local(ref) == "0":
            mapped[key] = "unassigned"
            continue
        if target in seen:
            mapped[key] = "shadowed-alias"
            continue
        if toon:
            idx = record["textures"][key]["index"]
        else:
            raw = texture_source(project, ref)
            with Image.open(io.BytesIO(raw)) as image:
                if target == "diffuseRamp" and (image.height != 1 or image.width < 2):
                    reject(key, "expected-single-row-ramp")
                    continue
                if target == "shadowColorLut" and (not 2 <= image.height <= 64 or image.width != image.height**2):
                    reject(key, "expected-horizontal-cube-LUT")
                    continue
                if target == "metallicRoughnessTexture":
                    r, g, _, a = image.convert("RGBA").split()
                    r_occlusion = g if key == "_MaskMap" else Image.new("L", image.size, 255)
                    roughness = ImageOps.invert(a)
                    if key == "_MetallicGlossMap":
                        scale_key = selected(("_GlossMapScale", "_Smoothness"))
                        gloss_scale = float(use(scale_key, "metallicRoughnessTexture.G", 1))
                        if not 0 <= gloss_scale <= 1:
                            raise ValueError("Smoothness multiplier outside [0, 1]")
                        roughness = a.point([round(255 - v * gloss_scale) for v in range(256)])
                    raw = image_bytes(Image.merge("RGB", (r_occlusion, roughness, r)))
                    mime = "image/png"
                elif target == "occlusionTexture":
                    red = image.convert("RGB").getchannel("G")
                    raw, mime = image_bytes(red.convert("RGB")), "image/png"
                else:
                    raw, mime = _image_payload(raw, image)
            # Legacy profiles may reserve their own lookup and coverage samplers.
            idx = texture(model, raw, mime, None if match else source_sampling(project, ref))
        seen.add(target)
        mapped[key] = target
        scale = vector(env.get("m_Scale", {}), "xy", [1, 1])
        offset = vector(env.get("m_Offset", {}), "xy")
        uv = [*scale, offset[0], 1 - scale[1] - offset[1]]
        if not all(math.isfinite(v) for v in uv):
            raise ValueError("Nonfinite material UV transform: " + key)
        if target in ("shadowColorLut", "diffuseRamp"):
            if uv != [1, 1, 0, 0]:
                reject(key + ".scaleOffset", "lookup-texture-transform-unsupported")
            if target == "diffuseRamp":
                profile.setdefault("features", []).append("diffuse-ramp")
            profile[target] = {"schemaVersion": 1, "texture": idx}
        else:
            transforms[target] = uv
            slot = {"index": idx}
            if target == "normalTexture":
                slot["scale"] = float(use("_BumpScale", "normalTexture.scale", 1))
            if target == "metallicRoughnessTexture":
                pbr.update(metallicFactor=1, roughnessFactor=1)
                if "_Metallic" in props:
                    mapped["_Metallic"] = "superseded-by-metallic-texture"
                for factor in ("_Smoothness", "_Glossiness"):
                    if mapped.get(factor) == "roughnessFactor":
                        mapped[factor] = "superseded-by-smoothness-texture"
                if key == "_MaskMap":
                    mat["occlusionTexture"] = {"index": idx}
            if target == "occlusionTexture":
                slot["strength"] = float(use("_OcclusionStrength", "occlusionTexture.strength", 1))
            container = pbr if target in ("baseColorTexture", "metallicRoughnessTexture") else mat
            container[target] = slot
    if "_OcclusionStrength" in props and "occlusionTexture" in mat:
        mat["occlusionTexture"]["strength"] = float(use("_OcclusionStrength", "occlusionTexture.strength", 1))
    if match and "occlusionTexture" in mat and "diffuseRamp" in profile:
        reject("occlusionTexture", "diffuse-ramp-occupies-native-occlusion-slot")
    distinct = {tuple(v) for v in transforms.values()}
    if len(distinct) > 1:
        reject("scaleOffset", "mixed-surface-transforms-require-independent-UVs")
    elif distinct and next(iter(distinct)) != (1, 1, 0, 0):
        mat["extras"]["unityUVBake"] = list(next(iter(distinct)))
    if not match:
        bind_stencil(project, data, props, mapped, mat,
                     lambda: texture(model, image_bytes(Image.new("RGB", (1, 1), "white")), "image/png"))
        transparent = mat["alphaMode"] == "BLEND"
    supported = {"_ALPHATEST_ON": clip, "_SURFACE_TYPE_TRANSPARENT": transparent,
                 "_ALPHABLEND_ON": transparent, "_ALPHAPREMULTIPLY_ON": transparent,
                 "_NORMALMAP": "normalTexture" in mat, "_EMISSION": "emissiveFactor" in mat,
                 "_METALLICSPECGLOSSMAP": "metallicRoughnessTexture" in pbr,
                 "_OCCLUSIONMAP": "occlusionTexture" in mat}
    for word in keywords:
        if not supported.get(word):
            reject("keyword." + word, "shader-keyword-unsupported-or-missing-input")
    preserved = {}
    if toon:
        for key, (category, value) in toon[1].items():
            mapped.setdefault(key, "unassigned" if category == "textures" and local(value.get("m_Texture")) == "0"
                              else "unityLilToon." + category)
        # Some alpha inputs are synthesized from the declared shader variant.
        mapped = {k: v for k, v in mapped.items() if k in toon[1]}
    for key in sorted(props.keys()-mapped.keys()-unsupported.keys()) if not toon else ():
        if getattr(project, "preserve_unity_properties", False):
            # Keep source values in a neutral extension. This is data driven
            # and independent of any project or shader name.
            preserved[original(key)] = props[key]
            mapped[key] = "unity-property-preserved"
        else:
            reject(key, "unmapped-material-property")
    if preserved:
        mat["extras"]["unityImportProperties"] = preserved
    report.append({"source": project.relative(obj.path), "fileID": obj.source_id,
                   "properties": len(toon[1]) if toon else len(props),
                   "mappedCount": len(mapped), "mapped": {original(k): v for k, v in mapped.items()},
                   "unsupported": {original(k): v for k, v in unsupported.items()},
                   "preservedCount": len(preserved), "scaleOffset": transforms, "keywords": keywords,
                   "invalidKeywords": sorted(set(keyword_list(data.get("m_InvalidKeywords"))))})
    if toon:
        report[-1]["profile"] = {"matchedBy": "lilToon", "shader": record["shader"],
                                 "textureSlots": sorted(record["textures"]), "class": profile["class"]}
        stylized.bind(mat, report[-1]["profile"])
    elif match:
        report[-1]["profile"] = match
    elif getattr(project, "preserve_unity_properties", False):
        report[-1]["profile"] = {"matchedBy": "fallback", "class": "generic"}
    mats = model.data.setdefault("materials", [])
    mats.append(mat)
    return len(mats)-1


def sidecar(path, identity, sampling=None):
    settings = {"texture": sampling} if sampling else {}
    write_json(path.with_suffix(path.suffix + ".azmeta"), {"schemaVersion": 1, "id": identity, "settings": settings})


def _force_environment_surface(compiler, single, identity):
    """Render imported environment shells from either side of their surface."""
    source = single.data["materials"][0]
    if source.get("doubleSided"):
        return
    source["doubleSided"] = True
    path = compiler.output / ("material-" + identity + ".azurematerial")
    if path.is_file():
        document = json.loads(path.read_text(encoding="utf-8"))
        document.setdefault("surface", {}).setdefault("materials", [])[0]["doubleSided"] = True
        write_json(path, document)


def surface_document(single, registry=None):
    """Build one portable surface and a content-addressed publication plan without touching files."""
    if registry is None:
        registry = {}
    source, = single.data["materials"]
    files = []
    surface = {"asset": {"version": "2.0"}, "materials": [deepcopy(source)]}
    surface["materials"][0]["extras"].pop("unityUVBake", None)
    images = {}
    for index, image in enumerate(single.data.get("images", [])):
        mime, encoded = image["uri"].split(",", 1)
        raw = base64.b64decode(encoded, validate=True)
        fingerprint = sha256(raw).hexdigest()
        extension = ".jpg" if mime.startswith("data:image/jpeg") else ".png"
        sampling = getattr(single, "unity_sampling", {}).get(index, {})
        name, fingerprint = image_key(fingerprint, extension, sampling, registry)
        identity = str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:image:" + fingerprint))
        files.append((name, identity, raw))
        images[str(index)] = {"asset": identity, "usage": "linear"}
    if images:
        surface["textures"] = single.data["textures"]
    return {"schemaVersion": 3, "typeId": "azure.profile", "parameters": {}, "textures": images, "surface": surface}, files


def ensure_material(compiler, reference, identity):
    """On refresh compile lazily referenced equipment templates from the same source."""
    known = getattr(compiler, "refreshed_materials", None)
    target = compiler.output / ("material-" + identity + ".azurematerial")
    if not target.is_file() or (known is not None and identity not in known):
        _, (_, actual) = material_slot(compiler, Model(), reference, 0)
        if actual != identity:
            raise ValueError("Mismatched Unity material id")
        if known is not None:
            known.add(identity)
    return target


def material_slot(compiler, model, reference, slot, *, environment=False):
    if local(reference) == "0":
        return None, None
    cache = getattr(compiler, "_unity_material_cache", None)
    if cache is None:
        cache = compiler._unity_material_cache = {}
    key = (reference.get("guid", "").lower(), local(reference))
    if key in cache:
        single, identity = cache[key]
        if environment:
            _force_environment_surface(compiler, single, identity)
        if str(single.data.get("materials", [{}])[0].get("name", "")).casefold() in {"skybox", "skydome"}:
            compiler.sky_shell_materials.add(identity)
        return bind_slot(model, single, identity, slot)
    obj = external(compiler.project, reference, "Material")
    single = Model()
    compile_material(compiler.project, single, obj, compiler.materials, reference)
    source = single.data["materials"][0]
    if environment:
        source["doubleSided"] = True
    if "materialStencil" in source["extras"]["azureRenderMaterial"]:
        compiler.material_stencil = True
    if not hasattr(compiler, "_unity_image_settings"):
        compiler._unity_image_settings = {}
    registry = compiler._unity_image_settings
    document, files = surface_document(single, registry)
    for index, (name, image_id, raw) in enumerate(files):
        path = compiler.output / name
        path.write_bytes(raw)
        sidecar(path, image_id, registry[name])
        if registry[name]:
            # Both glTF slots and standalone materials must resolve the same image metadata.
            single.data["images"][index] = {"uri": name}
            compiler.materials[-1].setdefault("imageSamplers", {})[name] = registry[name]
    identity = str(uuid.uuid5(uuid.NAMESPACE_URL, "unity:material:" + reference["guid"] + ":" + local(reference)))
    if str(source.get("name", "")).casefold() in {"skybox", "skydome"}:
        compiler.sky_shell_materials.add(identity)
    path = compiler.output / ("material-" + identity + ".azurematerial")
    write_json(path, document)
    sidecar(path, identity)
    compiler.materials[-1]["asset"] = "assets:/" + path.name
    cache[key] = (single, identity)
    return bind_slot(model, single, identity, slot)


def bind_slot(model, single, identity, slot):
    source = single.data["materials"][0]
    material = deepcopy(source)
    if "extensions" in source:
        used = model.data.setdefault("extensionsUsed", [])
        for extension in source["extensions"]:
            if extension not in used:
                used.append(extension)
    images = model.data.setdefault("images", [])
    textures = model.data.setdefault("textures", [])
    indices = {}
    for index, image in enumerate(single.data.get("images", [])):
        if image not in images:
            images.append(image)
        entry = {"source": images.index(image)}
        if entry not in textures:
            textures.append(entry)
        indices[index] = textures.index(entry)

    def remap(value):
        if isinstance(value, list):
            for child in value:
                remap(child)
        elif isinstance(value, dict):
            for key, child in value.items():
                if key == "stylizedToon":
                    stylized.remap(child, indices)
                elif key == "unityLilToon":
                    remap(child["textures"])
                elif key in ("index", "texture") and isinstance(child, int):
                    value[key] = indices[child]
                else:
                    remap(child)

    remap(material)
    slot_name = f"unity-slot-{slot}"
    material.setdefault("extras", {})["azureSlotId"] = slot_name
    model.data.setdefault("materials", []).append(material)
    return len(model.data["materials"])-1, (slot_name, identity)


def bake_surface_uvs(model):
    baked = {}
    for mesh in model.data.get("meshes", []):
        for primitive in mesh["primitives"]:
            if "material" not in primitive:
                continue
            material = model.data["materials"][primitive["material"]]
            transform = material.get("extras", {}).get("unityUVBake")
            if transform is None:
                continue
            attrs = primitive["attributes"]
            if "TEXCOORD_0" not in attrs:
                raise ValueError("Material scaleOffset requires UV0")
            index = attrs["TEXCOORD_0"]
            key = (index, tuple(transform))
            if key not in baked:
                accessor = model.data["accessors"][index]
                view = model.data["bufferViews"][accessor["bufferView"]]
                if accessor["type"] != "VEC2" or accessor["componentType"] != 5126 or view.get("byteStride", 8) != 8:
                    raise ValueError("Expected packed float UV0 from mesh importer")
                start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
                end = start + accessor["count"] * 8
                sx, sy, ox, oy = transform
                uv = struct.iter_unpack("<2f", model.buffer[start:end])
                baked[key] = model.accessor([(sx*u+ox, sy*v+oy) for u,v in uv], "VEC2")
            attrs["TEXCOORD_0"] = baked[key]
    for material in model.data.get("materials", []):
        material.get("extras", {}).pop("unityUVBake", None)


def lightmap(compiler, model, renderer):
    bake_surface_uvs(model)
    data = renderer.data
    if "m_LightmapIndex" not in data:
        return None
    index = int(data["m_LightmapIndex"])
    if index in (65535, 65534, -1, -2):
        return None
    ref = compiler.lightmaps.get(index)
    if not ref:
        compiler.project.warning(renderer, "m_LightmapIndex", "unresolved-lightmap-atlas")
        return None
    if renderer.kind != "MeshRenderer":
        compiler.project.warning(renderer, "m_LightmapIndex", "dynamic-renderer-lightmap-unsupported")
        return None
    primitives = model.data["meshes"][0]["primitives"]
    if any("TEXCOORD_1" not in prim["attributes"] for prim in primitives):
        compiler.project.warning(renderer, "m_LightmapIndex", "lightmap-requires-UV1")
        return None
    scale = data.get("m_LightmapTilingOffset", data.get("m_LightmapScaleOffset", {}))
    sx, sy, ox, oy = vector(scale, "xyzw", [1, 1, 0, 0])
    adjusted = [sx, sy, ox, 1-sy-oy]
    for accessor in {p["attributes"]["TEXCOORD_1"] for p in primitives}:
        view = model.data["bufferViews"][model.data["accessors"][accessor]["bufferView"]]
        start = view["byteOffset"]
        raw_uv = memoryview(model.buffer)[start:start + view["byteLength"]]
        if any(not (0 <= sx*u+ox <= 1 and 0 <= sy*v+adjusted[3] <= 1) for u,v in struct.iter_unpack("<2f", raw_uv)):
            compiler.project.warning(renderer, "m_LightmapIndex", "transformed-UV1-outside-atlas")
            return None
    path = compiler.project.resolve(ref)
    if path.suffix.lower() not in (".png", ".asset"):
        compiler.project.warning(renderer, "m_LightmapIndex", "linear-RGB-PNG-atlas-required")
        return None
    raw = texture_source(compiler.project, ref)
    with Image.open(io.BytesIO(raw)) as image:
        if image.mode not in ("RGB", "RGBA"):
            compiler.project.warning(renderer, "m_LightmapIndex", "linear-RGB-PNG-atlas-required")
            return None
    for prim in primitives:
        if "material" not in prim:
            model.data.setdefault("materials", []).append({"name":"Baked surface"})
            prim["material"] = len(model.data["materials"])-1
    bound = []
    for i in sorted({prim["material"] for prim in primitives}):
        mat = model.data["materials"][i]
        profile = mat.get("extras", {}).get("azureRenderMaterial", {})
        if (mat.get("alphaMode", "OPAQUE") != "OPAQUE" or profile.get("class", "generic") != "generic"
                or profile.get("surface") or "KHR_materials_transmission" in mat.get("extensions", {})):
            compiler.project.warning(renderer, "m_LightmapIndex", "lightmap-requires-opaque-generic-material")
            continue
        if "occlusionTexture" in mat or profile.get("diffuseRamp") or profile.get("faceSdf"):
            compiler.project.warning(renderer, "m_LightmapIndex", "occupied-occlusion-or-style-mask-slot")
            continue
        bound.append(mat)
    if not bound:
        return None
    binding = {"schemaVersion": 1, "texture": texture(model, raw, "image/png"), "scaleOffset": adjusted, "intensity": 1}
    for mat in bound:
        stylized.for_lightmap(mat)
        mat.setdefault("extras", {})["azureLightmap"] = binding
    return {"index": index, "texture": compiler.project.relative(path), "scaleOffset": adjusted}
