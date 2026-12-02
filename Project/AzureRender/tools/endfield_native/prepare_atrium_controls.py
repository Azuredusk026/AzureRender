"""Materialize a private atrium project with the gameplay follow camera selected."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
import tempfile
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from fit_captured_emitter_phase import make_patch, unique


FACE_MATERIAL_ID = "bb40e191-8bee-50ec-9830-2f6656e3ec3a"
FACE_MASK_LEVEL_ZERO_ID = "f904c6bc-9ff0-5a74-b848-3641dbd12e77"
FACE_MASK_AUTHORED_ID = "51aead21-b84f-5607-9afe-aa15be857e25"
HAIR_SHADOW_MATERIAL_ID = "033cb597-27a2-515e-9be9-471d50743988"
HAIR_SHADOW_MODEL = "hero-idle-opaque-overlays.glb"
HAIR_SHADOW_MODEL_SHA256 = "f1c10b1ec6e3c88ec3e33a9a8036e2ff9534b6ea25160d427ee48102d1c0de67"
HAIR_SHADOW_SOURCE_SHA256 = "c99017bfae92a2cb697aa976a54018240779deb01541a292a7a137e6bad1359e"
HAIR_SHADOW_RECEIVER_SHA256 = "d088deb0521d47d43c6e2272083076227264e629941a1b71f62362d4c963ab80"
HAIR_SHADOW_DEPTH_SHA256 = "6d76377648e6b2015cc7e0b17f7caacfcbebddbb0b398f2a87134b0735783539"
BODY_MATERIAL_ID = "89d76420-10fe-5b1a-80a3-0880ad842506"
BODY_CONTROL_SHA256 = "14d304b0f39380a4189ed7c27bcbb118f34ae80214ca39193082fb12404bf596"
BODY_QUALIFIED_SHA256 = "40a48756bb0b1ec9092a52bb576c9b653493380d4db94ea1182a95fddacad682"
EYE_SHADOW_MATERIAL_ID = "67d632b6-c69f-5d87-9728-9da8bbedef8d"
IRIS_MATERIAL_ID = "f919b7a6-ca12-5772-b0e2-83cd5b5a046a"
EYE_SHADOW_SOURCE_SHA256 = "37330f67d1f6f9f5ba6113a3786b85cfdf45f2993aea883e8e8a4d5fd3f54940"
EYE_SHADOW_RECEIVER_SHA256 = "ff05aa906479bf8d9d494f5573c4a638fd8845cd0a28c110c0e52fe3a5eaa795"


def apply_logistics_phase(scene, patch):
    """Apply the emitter phase only when the verified node and animator still match."""
    if not isinstance(patch, list) or len(patch) != 5 or not isinstance(patch[-1], dict):
        raise ValueError("Expected four emitter checks followed by a startTime addition")
    phase = patch[-1].get("value")
    if type(phase) not in (int, float) or not math.isfinite(phase) or not 0 <= phase <= 600:
        raise ValueError("Expected a finite animator start time between 0 and 600 seconds")
    identity = "moving-logistics-down_b_s04"
    expected = make_patch(scene, {"file": "down_b_s04.glb"}, identity, phase)
    if patch != expected:
        raise ValueError("Logistics phase patch does not match the supplied playable scene")
    _, node = unique(scene["nodes"], "id", identity)
    node["components"]["azure.animator"]["data"]["startTime"] = phase


def apply_rear_corridor_floor(scene):
    """Install the static support for the measured lower band of the rear corridor."""
    nodes = {node["id"]: node for node in scene["nodes"]}
    resources = {resource["id"]: resource["asset"] for resource in scene["resources"]}
    floor_asset = "0df55674-dd19-43cf-815c-427b8189bd5d"
    expected_draws = {
        "exchange-node-17926049248404958-526": (
            [2.7783026695251465, 0.8977275490760803, 43.62732696533203], 1.179502010345459),
        "exchange-node-17926049248404984-532": (
            [2.778303623199463, 0.897727906703949, 36.55004119873047], 0.5016989707946777),
    }

    def transform(node):
        return node.get("components", {}).get("azure.transform", {}).get("data", {})

    basis = transform(nodes.get("captured-world-basis", {}))
    if basis != {"translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": [-1, 1, 1]}:
        raise ValueError("Unexpected atrium coordinate basis")
    for identity, (origin, scale_z) in expected_draws.items():
        draw = nodes.get(identity, {})
        parent = nodes.get(draw.get("parentId"), {})
        if (resources.get(draw.get("resourceId")) != floor_asset or
                transform(draw) != {"translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1]} or
                parent.get("parentId") != "captured-world-basis" or
                transform(parent) != {"translation": origin, "rotation": [0, 0, 0], "scale": [1, 1, scale_z]}):
            raise ValueError("Unexpected rear corridor floor layout")

    identity = "rear-corridor-floor-collision"
    if identity in nodes:
        raise ValueError("Rear corridor floor collision is already installed")
    scene["nodes"].append({
        "id": identity,
        "name": "后向通道地面碰撞",
        "resourceId": "",
        "components": {
            "azure.transform": {"type": "azure.transform", "version": 1,
                                "data": {"translation": [0, 0.7985, 38.675]}},
            "azure.rigid-body": {"type": "azure.rigid-body", "version": 3,
                                 "data": {"shape": "box", "halfExtent": [1.2, 0.1, 4.875]}},
            "azure.renderable": {"type": "azure.renderable", "version": 1,
                                  "data": {"visible": False}},
        },
    })


def apply_rear_portal_wall(scene):
    """Use the captured opaque portal mesh as a static collider."""
    _, draw = unique(scene["nodes"], "id", "exchange-node-17926049248406303-733")
    _, parent = unique(scene["nodes"], "id", draw["parentId"])
    _, basis = unique(scene["nodes"], "id", "captured-world-basis")
    _, resource = unique(scene["resources"], "id", draw["resourceId"])
    asset = "b0605a6a-8344-43ee-a18d-436bad176c9a"
    scale = [1, 1, 1]
    origin = [-0.07227212190628052, 1.061997413635254, 37.1617546081543]
    yaw = 5.008955668017734e-06
    if (resource.get("asset") != asset or
            draw["components"]["azure.renderable"]["data"] != {"primitiveIndex": 0, "visible": True} or
            draw["components"]["azure.transform"]["data"] != {
                "translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": scale} or
            parent.get("parentId") != basis["id"] or
            parent["components"]["azure.transform"]["data"] != {
                "translation": origin, "rotation": [180, yaw, 180], "scale": scale} or
            basis.get("parentId") or basis["components"]["azure.transform"]["data"] != {
                "translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": [-1, 1, 1]}):
        raise ValueError("Unexpected rear portal mesh or transform")

    identity = "rear-portal-wall-collision"
    if any(node["id"] == identity for node in scene["nodes"]):
        raise ValueError("Rear portal wall collision is already installed")
    # The physics loader consumes the local transform. Bake the captured basis into this root node.
    scene["nodes"].append({
        "id": identity,
        "name": "后门廊墙体碰撞",
        "resourceId": "",
        "components": {
            "azure.transform": {"type": "azure.transform", "version": 1,
                                "data": {"translation": [-origin[0], origin[1], origin[2]],
                                         "rotation": [0, yaw, 0], "scale": [1, 1, -1]}},
            "azure.rigid-body": {"type": "azure.rigid-body", "version": 3,
                                 "data": {"shape": "mesh", "mesh": asset}},
            "azure.renderable": {"type": "azure.renderable", "version": 1,
                                  "data": {"visible": False}},
        },
    })


def cloth_depth_material(source, scene, mounts):
    """Select the qualified transparent material bound to the playable character."""
    name = "M_actor_laevat_cloth_03"
    identity = "17024246-ec8a-5c32-b68c-b6f1f9d8ff10"
    _, hero = unique(scene["nodes"], "id", "hero")
    if hero.get("materialSlots", {}).get("name:" + name) != identity or "candidate" not in mounts:
        raise ValueError("服饰三材质绑定与已验收的联合工程不符")

    relative = Path(mounts["candidate"]) / "linear-display-materials/material-3.azurematerial"
    path = source / relative
    metadata = json.loads(path.with_suffix(".azurematerial.azmeta").read_bytes())
    document = json.loads(path.read_bytes())
    materials = document.get("surface", {}).get("materials", [])
    if (metadata.get("id") != identity or document.get("typeId") != "azure.profile" or
            document.get("schemaVersion") != 3 or len(materials) != 1):
        raise ValueError("服饰三材质文档身份与已验收输入不符")

    material = materials[0]
    profile = material.get("extras", {}).get("azureRenderMaterial", {})
    policy = {"schemaVersion": 1, "write": True, "compare": "less-or-equal"}
    if (material.get("name") != name or material.get("alphaMode") != "BLEND" or
            profile.get("schemaVersion") != 2 or profile.get("class") != "fabric" or
            "composite" in profile or profile.get("blendDepth", policy) != policy):
        raise ValueError("服饰三材质需要可用的透明深度配置")
    profile["blendDepth"] = policy
    return relative, document


def read_qualified_face_mask(path):
    payload = path.read_bytes()
    metadata = path.with_suffix(".dds.azmeta").read_bytes()
    if (hashlib.sha256(payload).hexdigest() != "e4d7865a20fad774cc896c4b821442bf1649d91207ca2715b1b01255f8ed55ab" or
            hashlib.sha256(metadata).hexdigest() != "1d5187a1ab37b25ffe1b622206ad7942fbac42a4cf6f4ffc77517a48e6a69a45"):
        raise ValueError("脸部遮罩须使用已核验的九层 DDS 及其资源元数据")
    return payload, metadata


def apply_face_mask_sampling(document, metadata, head_node):
    """Bind the qualified mip chain while preserving the pose-specific basis."""
    materials = document.get("surface", {}).get("materials", [])
    if (metadata.get("id") != FACE_MATERIAL_ID or document.get("typeId") != "azure.profile" or
            document.get("schemaVersion") != 3 or len(materials) != 1):
        raise ValueError("脸部距离场材质身份与联合工程不符")

    material = materials[0]
    profile = material.get("extras", {}).get("azureRenderMaterial", {})
    sdf = profile.get("faceSdf", {})
    textures = document.get("textures", {})
    binding = textures.get(str(sdf.get("maskTexture")), {})
    dependencies = metadata.get("dependencies", [])
    if (material.get("name") != "M_actor_laevat_face_01" or profile.get("class") != "face" or
            sdf.get("schemaVersion") != 2 or sdf.get("headNode") != head_node or
            len(sdf.get("headBasis", [])) != 9 or "maskSampling" in sdf or
            binding.get("asset") != FACE_MASK_LEVEL_ZERO_ID or binding.get("usage") != "linear" or
            sum(texture.get("asset") == FACE_MASK_LEVEL_ZERO_ID for texture in textures.values()) != 1 or
            dependencies.count(FACE_MASK_LEVEL_ZERO_ID) != 1 or FACE_MASK_AUTHORED_ID in dependencies):
        raise ValueError("脸部距离场材质的遮罩或头部绑定与已验收输入不符")

    sdf["maskSampling"] = "authored-mip"
    binding["asset"] = FACE_MASK_AUTHORED_ID
    dependencies[dependencies.index(FACE_MASK_LEVEL_ZERO_ID)] = FACE_MASK_AUTHORED_ID


def face_mask_assets(source, scene, mounts, authored_mask):
    _, hero = unique(scene["nodes"], "id", "hero")
    if (hero.get("materialSlots", {}).get("name:M_actor_laevat_face_01") != FACE_MATERIAL_ID or
            "candidate" not in mounts or "character" not in mounts):
        raise ValueError("脸部距离场材质绑定与联合工程不符")
    level_zero = source / mounts["character"] / "restored-images/image-21.png"
    if hashlib.sha256(level_zero.read_bytes()).hexdigest() != "db38cc2209f2069080dbf0f8f324f5b12ee370337a64225b84a2e31b01a97689":
        raise ValueError("正式脸部遮罩和预制层级的第零层须使用已核验的内容")

    material = Path(mounts["candidate"]) / "linear-display-materials/material-8.azurematerial"
    material_metadata = material.with_suffix(".azurematerial.azmeta")
    new_mask = material.with_name("face-mask-authored.dds")
    new_mask_metadata = new_mask.with_suffix(".dds.azmeta")
    if (source / new_mask).exists() or (source / new_mask_metadata).exists():
        raise FileExistsError(source / new_mask)
    document = json.loads((source / material).read_bytes())
    metadata = json.loads((source / material_metadata).read_bytes())
    apply_face_mask_sampling(document, metadata, "Bip001_Head")
    payload, texture_metadata = read_qualified_face_mask(authored_mask)
    return {material: (json.dumps(document, ensure_ascii=False) + "\n").encode(),
            material_metadata: (json.dumps(metadata, ensure_ascii=False) + "\n").encode(),
            new_mask: payload, new_mask_metadata: texture_metadata}


def configure_rail_contact(project, mounts, scene):
    """Extend the atrium rail's lower collision surface and fit the camera probe."""
    _, railing = unique(scene["nodes"], "id", "native-railing-collision")
    rail_body = railing["components"]["azure.rigid-body"]["data"]
    if rail_body.get("mesh") != "assets:/native-railing-collision.glb":
        raise ValueError("Unexpected atrium rail binding")
    _, camera = unique(scene["nodes"], "id", "camera")
    follow = camera["components"]["azure.third-person-camera"]["data"]
    if follow.get("target") != "hero":
        raise ValueError("Expected a follow camera targeting hero")

    mesh = project / mounts["assets"] / "native-railing-collision.glb"
    data = bytearray(mesh.read_bytes())
    if hashlib.sha256(data).hexdigest() != "db2b66649f9d08e58840861f9e26de5a6de2a3ded05f67d05f047dc42976a766":
        raise ValueError("Unexpected atrium rail collision mesh")
    json_length = struct.unpack_from("<I", data, 12)[0]
    gltf = json.loads(data[20:20 + json_length])
    attribute = gltf["meshes"][0]["primitives"][0]["attributes"]["POSITION"]
    accessor = gltf["accessors"][attribute]
    view = gltf["bufferViews"][accessor["bufferView"]]
    start = 28 + json_length + view["byteOffset"] + accessor.get("byteOffset", 0)
    bottom = top = 0
    for vertex in range(accessor["count"]):
        offset = start + vertex * view.get("byteStride", 12) + 4
        height = struct.unpack_from("<f", data, offset)[0]
        if abs(height - 1.17) < .00001:
            struct.pack_into("<f", data, offset, 1.01)
            bottom += 1
        elif abs(height - 1.28261) < .00001:
            struct.pack_into("<f", data, offset, 1.90)
            top += 1
    if (bottom, top) != (324, 324):
        raise ValueError("Unexpected atrium rail collision topology")

    temporary = mesh.with_suffix(".staged")
    with temporary.open("xb") as stream:
        stream.write(data)
    temporary.replace(mesh)
    follow["collisionRadius"] = .14


def apply_body_base_color(document, metadata):
    materials = document.get("surface", {}).get("materials", [])
    if (metadata.get("id") != BODY_MATERIAL_ID or document.get("typeId") != "azure.profile" or
            document.get("schemaVersion") != 3 or len(materials) != 1):
        raise ValueError("体表底色材质身份与联合工程不符")
    material = materials[0]
    extras = material.get("extras", {})
    colors = extras.get("nativeCharacterProfileSource", {}).get("colors", {})
    native_color = colors.get("_BaseColor")
    pbr = material.get("pbrMetallicRoughness", {})
    if (material.get("name") != "M_actor_laevat_body_01" or
            extras.get("azureRenderMaterial", {}).get("class") != "skin" or
            native_color != [1, 1, 1, 1] or
            pbr.get("baseColorFactor") not in ([.98, .93, .89, 1], native_color)):
        raise ValueError("体表底色与已验收的源材料不符")
    pbr["baseColorFactor"] = list(native_color)


def body_base_material(source, scene, mounts):
    _, hero = unique(scene["nodes"], "id", "hero")
    if hero.get("materialSlots", {}).get("name:M_actor_laevat_body_01") != BODY_MATERIAL_ID or "candidate" not in mounts:
        raise ValueError("体表底色材质绑定与联合工程不符")
    relative = Path(mounts["candidate"]) / "linear-display-materials/material-0.azurematerial"
    path = source / relative
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() not in (BODY_CONTROL_SHA256, BODY_QUALIFIED_SHA256):
        raise ValueError("体表底色输入的 SHA-256 与验收收据不符")
    document = json.loads(raw)
    metadata = json.loads(path.with_suffix(".azurematerial.azmeta").read_bytes())
    apply_body_base_color(document, metadata)
    payload = json.dumps(document, ensure_ascii=False, indent=2).replace("\n", "\r\n").encode()
    if hashlib.sha256(payload).hexdigest() != BODY_QUALIFIED_SHA256:
        raise ValueError("体表底色输出的 SHA-256 与验收收据不符")
    return relative, payload


def apply_hair_shadow_depth(material):
    extras = material.get("extras", {})
    profile = extras.get("azureRenderMaterial", {})
    composite = profile.get("composite", {})
    source = extras.get("nativeCharacterProfileSource", {}).get("floats", {})
    if (material.get("name") != "M_hairshadow_common_04" or material.get("alphaMode") != "BLEND" or
            profile.get("class") != "overlay" or composite.get("schemaVersion") != 1 or
            composite.get("mode") != "multiply" or source.get("_EnablePreDepthPass") != 1):
        raise ValueError("蒙皮发影材质与原生前置深度字段不符")
    composite.update(receiver="face", depthPrepass=True)


def hair_shadow_asset(source, scene, mounts):
    _, hero = unique(scene["nodes"], "id", "hero")
    _, resource = unique(scene["resources"], "id", hero["resourceId"])
    if (hero.get("materialSlots", {}).get("name:M_hairshadow_common_04") != HAIR_SHADOW_MATERIAL_ID or
            resource.get("asset") != f"character:/{HAIR_SHADOW_MODEL}" or
            not {"candidate", "character"}.issubset(mounts)):
        raise ValueError("蒙皮发影的模型或材质槽与验收收据不符")
    with (source / mounts["character"] / HAIR_SHADOW_MODEL).open("rb") as model:
        if hashlib.file_digest(model, "sha256").hexdigest() != HAIR_SHADOW_MODEL_SHA256:
            raise ValueError("蒙皮发影模型的 SHA-256 与验收收据不符")

    relative = Path(mounts["candidate"]) / "linear-display-materials/material-10.azurematerial"
    path = source / relative
    raw = path.read_bytes()
    valid_digests = (HAIR_SHADOW_SOURCE_SHA256, HAIR_SHADOW_RECEIVER_SHA256, HAIR_SHADOW_DEPTH_SHA256)
    if hashlib.sha256(raw).hexdigest() not in valid_digests:
        raise ValueError("蒙皮发影材质的 SHA-256 与验收收据不符")
    document = json.loads(raw)
    metadata = json.loads(path.with_suffix(".azurematerial.azmeta").read_bytes())
    materials = document.get("surface", {}).get("materials", [])
    if (metadata.get("id") != HAIR_SHADOW_MATERIAL_ID or document.get("typeId") != "azure.profile" or
            document.get("schemaVersion") != 3 or len(materials) != 1):
        raise ValueError("蒙皮发影材质身份与验收收据不符")
    apply_hair_shadow_depth(materials[0])
    text = json.dumps(document, ensure_ascii=False, indent=2) + "\n"
    payload = text.replace("\n", "\r\n").encode("utf-8")
    if hashlib.sha256(payload).hexdigest() != HAIR_SHADOW_DEPTH_SHA256:
        raise ValueError("蒙皮发影的生成材质与验收收据不符")
    return relative, payload


def apply_eye_shadow_receiver(material):
    extras = material.get("extras", {})
    profile = extras.get("azureRenderMaterial", {})
    composite = profile.get("composite", {})
    native = extras.get("nativeCharacterProfileSource", {})
    floats = native.get("floats", {})
    if (material.get("name") != "M_eyewhiteshadow_common_01" or material.get("alphaMode") != "BLEND" or
            profile.get("class") != "overlay" or composite.get("schemaVersion") != 1 or
            composite.get("mode") != "multiply" or floats.get("_DisableDrawUnderHair") != 1 or
            floats.get("_EnablePreDepthPass") != 0 or "DISABLE_DRAW_UNDER_HAIR" not in native.get("keywords", [])):
        raise ValueError("眼周材质与来源覆盖约束不符")
    composite["receiver"] = "eye"


def eye_shadow_asset(source, scene, mounts):
    _, hero = unique(scene["nodes"], "id", "hero")
    _, resource = unique(scene["resources"], "id", hero["resourceId"])
    slots = hero.get("materialSlots", {})
    if (slots.get("name:M_eyewhiteshadow_common_01") != EYE_SHADOW_MATERIAL_ID or
            slots.get("iris") != IRIS_MATERIAL_ID or resource.get("asset") != f"character:/{HAIR_SHADOW_MODEL}" or
            not {"candidate", "character"}.issubset(mounts)):
        raise ValueError("眼周和虹膜的模型或材质槽与验收输入不符")
    with (source / mounts["character"] / HAIR_SHADOW_MODEL).open("rb") as model:
        if hashlib.file_digest(model, "sha256").hexdigest() != HAIR_SHADOW_MODEL_SHA256:
            raise ValueError("眼周蒙皮模型的 SHA-256 与验收输入不符")
    relative = Path(mounts["candidate"]) / "linear-display-materials/material-7.azurematerial"
    path = source / relative
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() not in (EYE_SHADOW_SOURCE_SHA256, EYE_SHADOW_RECEIVER_SHA256):
        raise ValueError("眼周材质的 SHA-256 与验收输入不符")
    document = json.loads(raw)
    metadata = json.loads(path.with_suffix(".azurematerial.azmeta").read_bytes())
    materials = document.get("surface", {}).get("materials", [])
    if (metadata.get("id") != EYE_SHADOW_MATERIAL_ID or document.get("typeId") != "azure.profile" or
            document.get("schemaVersion") != 3 or len(materials) != 1):
        raise ValueError("眼周材质身份与验收输入不符")
    apply_eye_shadow_receiver(materials[0])
    payload = (json.dumps(document, ensure_ascii=False, indent=2) + "\n").replace("\n", "\r\n").encode("utf8")
    if hashlib.sha256(payload).hexdigest() != EYE_SHADOW_RECEIVER_SHA256:
        raise ValueError("眼周生成材质的 SHA-256 与验收输入不符")
    return relative, payload


def prepare(source, destination, logistics_patch=None, *, rear_floor=False, rear_wall=False, cloth_depth=False,
            face_mask_mips=None, rail_contact=False, hair_shadow_depth=False, body_base_color=False,
            portal_pillars=False, eye_shadow_receiver=False):
    source = source.resolve(strict=True)
    destination = destination.resolve()
    if destination.is_relative_to(source.parent):
        raise ValueError("Choose an output directory outside the input project")
    if destination.exists():
        raise FileExistsError(destination)
    project = json.loads(source.read_bytes())
    mounts = {m["name"]: m["path"] for m in project["mounts"]}
    mount_paths = [Path(folder) for folder in mounts.values()]
    if any(path.anchor or ".." in path.parts or not path.parts or
           not (source.parent / path).resolve().is_relative_to(source.parent) or
           not (source.parent / path).is_dir()
           for path in mount_paths):
        raise ValueError("Expected local project mount directories")

    level_mount, level_name = project["startupScene"].split(":/", 1)
    level = (source.parent / mounts[level_mount] / level_name).resolve()
    relative_level = level.relative_to(source.parent)
    scene = json.loads(level.read_bytes())
    if logistics_patch is not None:
        apply_logistics_phase(scene, json.loads(logistics_patch.read_bytes()))
    if rear_floor:
        apply_rear_corridor_floor(scene)
    if rear_wall:
        apply_rear_portal_wall(scene)
    camera = next(n["components"] for n in scene["nodes"] if n["id"] == "camera")
    follow = camera["azure.third-person-camera"]["data"]
    captured_camera = camera["azure.camera"]["data"]
    if (follow["target"] != "hero" or
            (not captured_camera["enabled"] and not (rear_floor or rear_wall or rail_contact or portal_pillars))):
        raise ValueError("Expected the captured scene camera and a follow camera targeting hero")
    captured_camera["enabled"] = False
    asset_updates = {}
    if portal_pillars:
        from atrium_portal_pillars import portal_pillar_assets
        asset_updates.update(portal_pillar_assets(source.parent, mounts, scene))
    if cloth_depth:
        path, document = cloth_depth_material(source.parent, scene, mounts)
        asset_updates[path] = (json.dumps(document, ensure_ascii=False) + os.linesep).encode()
    if face_mask_mips is not None:
        asset_updates.update(face_mask_assets(source.parent, scene, mounts, face_mask_mips))
    if hair_shadow_depth:
        path, payload = hair_shadow_asset(source.parent, scene, mounts)
        asset_updates[path] = payload
    if body_base_color:
        path, payload = body_base_material(source.parent, scene, mounts)
        asset_updates[path] = payload
    if eye_shadow_receiver:
        path, payload = eye_shadow_asset(source.parent, scene, mounts)
        asset_updates[path] = payload

    destination.parent.mkdir(parents=True, exist_ok=True)
    # The published project appears only after every mount has been copied.
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        staged = Path(temporary) / "project"
        staged.mkdir()
        for folder in mounts.values():
            if folder == mounts[level_mount]:
                target = staged / relative_level
                target.parent.mkdir(parents=True, exist_ok=True)
                meta = level.with_name(level.name + ".azmeta")
                shutil.copy2(meta, target.with_name(meta.name))
            else:
                shutil.copytree(source.parent / folder, staged / folder)
        if rail_contact:
            configure_rail_contact(staged, mounts, scene)
        (staged / relative_level).write_bytes((json.dumps(scene, ensure_ascii=False) + "\n").encode())
        for asset, payload in asset_updates.items():
            (staged / asset).write_bytes(payload)
        shutil.copy2(source, staged / source.name)
        deadline = time.monotonic() + 2
        while True:
            if destination.exists():
                raise FileExistsError(destination)
            try:
                staged.rename(destination)
                break
            except PermissionError as error:
                if getattr(error, "winerror", None) not in (5, 32, 33) or time.monotonic() >= deadline:
                    raise
                time.sleep(0.05)
    return destination / source.name


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Private playable.azureproject")
    parser.add_argument("destination", type=Path, help="New independent project directory")
    parser.add_argument("--logistics-patch", type=Path, help="Verified downward logistics emitter patch")
    parser.add_argument("--rear-floor", action="store_true", help="Install the rear corridor floor collider")
    parser.add_argument("--rear-wall", action="store_true", help="Install the rear portal wall collider")
    parser.add_argument("--portal-pillars", action="store_true", help="Install the atrium portal pillar surfaces")
    parser.add_argument("--cloth-depth", action="store_true", help="Enable the qualified transparent fabric depth policy")
    parser.add_argument("--face-mask-mips", type=Path, help="Use the qualified DDS face mask and its .azmeta sidecar")
    parser.add_argument("--rail-contact", action="store_true", help="Install the atrium rail collision profile")
    parser.add_argument("--hair-shadow-depth", action="store_true", help="Use the qualified skinned hair shadow depth profile")
    parser.add_argument("--body-base-color", action="store_true", help="Use the qualified source tint for the playable character skin")
    parser.add_argument("--eye-shadow-receiver", action="store_true", help="Limit the playable eye-shadow multiply layer to eye surfaces")
    args = parser.parse_args()
    print(prepare(args.source, args.destination, args.logistics_patch, rear_floor=args.rear_floor,
                  rear_wall=args.rear_wall, cloth_depth=args.cloth_depth, face_mask_mips=args.face_mask_mips,
                  rail_contact=args.rail_contact, hair_shadow_depth=args.hair_shadow_depth,
                  body_base_color=args.body_base_color, portal_pillars=args.portal_pillars,
                  eye_shadow_receiver=args.eye_shadow_receiver))
