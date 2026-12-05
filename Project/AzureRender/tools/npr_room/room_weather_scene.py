"""Assemble source sky radiance and window particles."""
import base64
import math
from pathlib import Path
import re

import numpy as np
from PIL import Image

from tools.build_face_sdf import write_glb
from tools.npr_room.pbr_materials import staging_metadata, write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once, update_ui_receipts
from tools.npr_room.room_window_particle_clip import bake_variant, read_samples
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.npr_room.story_chapters import lua_value

import json
import os
from uuid import NAMESPACE_URL, uuid5


def read_radiance(stream):
    if stream.readline().strip() != b"#?RADIANCE":
        raise ValueError("Expected a Radiance HDR image")
    format_found = False
    for _ in range(32):
        line = stream.readline()
        if line in (b"\n", b"\r\n"):
            break
        format_found |= line.strip() == b"FORMAT=32-bit_rle_rgbe"
    match = re.fullmatch(rb"-Y (\d+) \+X (\d+)\r?\n", stream.readline())
    if not format_found or not match:
        raise ValueError("Expected Radiance RGBE scanlines in -Y +X order")
    height, width = map(int, match.groups())
    if not 1 <= height <= 4096 or not 8 <= width <= 8192 or height * width > 8 * 1024**2:
        raise ValueError("Radiance panorama exceeds its bounds")
    encoded = np.empty((height, width, 4), dtype=np.uint8)
    for scanline in encoded:
        if stream.read(4) != bytes((2, 2, width >> 8, width & 255)):
            raise ValueError("Invalid Radiance scanline")
        for channel in scanline.T:
            offset = 0
            while offset < width:
                length = int.from_bytes(stream.read(1), "big")
                repeats = length > 128
                count = length - 128 if repeats else length
                segment = stream.read(1 if repeats else count)
                if not 0 < count <= width - offset or len(segment) != (1 if repeats else count):
                    raise ValueError("Incomplete Radiance channel")
                channel[offset:offset + count] = segment[0] if repeats else np.frombuffer(segment, dtype=np.uint8)
                offset += count
    power = encoded[..., 3:].astype(np.int16) - 136
    return np.ldexp(encoded[..., :3].astype(np.float32), power)


def encode_material_radiance(linear):
    if not np.isfinite(linear).all() or linear.min() < 0:
        raise ValueError("Panorama needs finite nonnegative radiance")
    scale = float(np.clip(linear.max(), 1, 16))
    unit = (linear / scale).clip(0, 1)
    srgb = np.where(unit <= .0031308, 12.92 * unit, 1.055 * unit**(1 / 2.4) - .055)
    pixels = np.rint(srgb * 255).astype(np.uint8)
    value = pixels.astype(np.float64) / 255
    restored = np.where(value <= .04045, value / 12.92, ((value + .055) / 1.055)**2.4) * scale
    return pixels, scale, float(np.abs(restored - linear).max())


def sky_mesh(columns, rows, radius):
    u, v = np.meshgrid(np.linspace(0, 1, columns + 1), np.linspace(0, 1, rows + 1))
    azimuth, elevation = (u - .5) * 2 * np.pi, v * np.pi
    ring = np.sin(elevation)
    position = np.stack((ring * np.cos(azimuth), np.cos(elevation), ring * np.sin(azimuth)), axis=-1)
    uv = np.stack((u, v), axis=-1)
    start = (np.arange(rows)[:, None] * (columns + 1) + np.arange(columns)).ravel()
    lower = start + columns + 1
    indices = np.stack((start, lower, start + 1, start + 1, lower, lower + 1), axis=1)
    return (position.reshape(-1, 3) * radius).astype("<f4"), uv.reshape(-1, 2).astype("<f4"), indices.astype("<u2").ravel()


def camera_sample_mask(source_positions, opacity, camera):
    points = np.asarray(source_positions, dtype=np.float64).reshape(-1, 3) * (1, 1, -1)
    eye = np.asarray(camera["position"])
    forward = np.asarray(camera["target"]) - eye
    forward = forward / np.linalg.norm(forward)
    right = np.cross(forward, camera["up"])
    right = right / np.linalg.norm(right)
    up = np.cross(right, forward)
    tangent = math.tan(math.radians(camera["fieldOfViewDegrees"]) / 2)
    delta = points - eye
    depth = delta @ forward
    return ((depth > camera["nearPlane"]) & (depth < camera["farPlane"]) &
            (np.abs(delta @ right) <= depth * tangent * camera["aspect"]) &
            (np.abs(delta @ up) <= depth * tangent) & (np.asarray(opacity) > 0))


def asset_id(role, key):
    return uuid5(NAMESPACE_URL, f"room-source-weather/{role}/{key}").hex


def panorama_model(directory, source, checksum, radius):
    with source.open("rb") as stream:
        linear = read_radiance(stream)
    pixels, scale, error = encode_material_radiance(linear)
    image = directory / f"sky-{checksum[:12]}.png"
    Image.fromarray(pixels).save(image)
    staging_metadata(image, asset_id("panorama", checksum), [], retain_source_snapshot=False)

    position, uv, indices = sky_mesh(96, 48, radius)
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
           "nodes": [{"name": "source-radiance", "mesh": 0}], "bufferViews": [], "accessors": []}
    binary = bytearray()
    positions = add_accessor(doc, binary, position.tobytes(), len(position), "VEC3", 5126)
    doc["accessors"][positions].update(min=position.min(axis=0).tolist(), max=position.max(axis=0).tolist())
    normals = add_accessor(doc, binary, (-position / radius).astype("<f4").tobytes(), len(position), "VEC3", 5126)
    texture = add_accessor(doc, binary, uv.tobytes(), len(uv), "VEC2", 5126)
    triangles = add_accessor(doc, binary, indices.tobytes(), indices.size, "SCALAR", 5123)
    profile = {"schemaVersion": 2, "class": "generic", "features": ["unlit-surface"],
               "radianceScale": scale, "surface": {"schemaVersion": 1, "lighting": "unlit"}}
    doc.update(
        images=[{"uri": image.name}], textures=[{"source": 0, "sampler": 0}],
        samplers=[{"wrapS": 10497, "wrapT": 33071}],
        materials=[{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}, "metallicFactor": 0},
                    "extras": {"azureRenderMaterial": profile}}],
        meshes=[{"primitives": [{"attributes": {"POSITION": positions, "NORMAL": normals, "TEXCOORD_0": texture},
                                 "indices": triangles, "material": 0}]}],
        buffers=[{"byteLength": len(binary), "uri": "data:application/octet-stream;base64," +
                  base64.b64encode(binary).decode("ascii")}])
    model = directory / f"sky-{checksum[:12]}.gltf"
    write(model, doc)
    staging_metadata(model, asset_id("sky", checksum), [], retain_source_snapshot=False)
    return model, {"sourceSHA256": checksum, "textureSHA256": digest(image), "radianceScale": scale,
                   "maxAbsoluteEncodingError": error, "dimensions": list(linear.shape[:2][::-1])}


def file_input(entry):
    path = Path(entry["path"])
    if digest(path) != entry["sha256"]:
        raise ValueError(f"Weather source hash differs: {path}")
    return path


def weather_script(path, phases, replaced):
    text = path.read_text(encoding="utf-8")
    if text.count("local function selectSky(index)") != 1:
        raise ValueError("Missing room sky selector")
    visible = lua_value(phases)
    legacy = lua_value(replaced)
    cover = r'''
local sampledWeather = PHASES
local replacedWeather = LEGACY
local selectSourceSky = selectSky
selectSky = function(index)
    selectSourceSky(index)
    local mode = sequence[index]
    for name, sky in pairs(sampledWeather) do
        assert(self:find(sky)):set("azure.renderable", "visible", name == mode)
    end
    for _, nodes in pairs(replacedWeather) do
        for _, node in ipairs(nodes) do
            assert(self:find(node)):set("azure.renderable", "visible", false)
        end
    end
end
'''
    path.write_text(text + cover.replace("PHASES", visible).replace("LEGACY", legacy), encoding="utf-8", newline="\n")


def install_panorama(room, level, spec):
    assets = room / "assets"
    directory = assets / "weather-radiance"
    directory.mkdir()
    phases, replaced, proof = {}, {}, {}
    camera = spec["camera"]
    radius = spec["radius"]
    if not level["renderSettings"]["shadowDistance"] < radius < camera["farPlane"]:
        raise ValueError("Panorama radius lies outside the sky range")
    node_ids = {node["id"] for node in level["nodes"]}
    for mode, row in spec["phases"].items():
        if not set(row["replaces"]) <= node_ids:
            raise ValueError(f"Unknown sky renderers for {mode}")
        filename, receipt = panorama_model(directory, file_input(row), row["sha256"], radius)
        identity = "source-weather-" + mode.lower()
        level["resources"].append({"id": identity, "asset": "assets:/" + filename.relative_to(assets).as_posix()})
        level["nodes"].append({"id": identity, "resourceId": identity, "components": {
            "azure.transform": {"type": "azure.transform", "version": 1, "data": {"translation": camera["position"]}},
            "azure.renderable": {"type": "azure.renderable", "version": 1, "data": {"visible": False}}}})
        phases[mode], replaced[mode] = identity, row["replaces"]
        proof[mode] = receipt | {"captureKind": row["captureKind"], "node": identity}
    weather_script(assets / spec["skyScript"], phases, replaced)
    return proof


def clock_window(path, graphs):
    text = path.read_text(encoding="utf-8")
    declaration = "function new_room_window_catalog(host, slot, options)\n"
    text = replace_once(text, declaration, f"local sampledWindowTracks = {lua_value(graphs)}\n" + declaration)
    marker = '                display:set("azure.renderable", "visible", option == entry)\n'
    change = r'''
            if (option == entry) ~= (option == selected) then
                for _, identity in ipairs(sampledWindowTracks[option.id] or {}) do
                    assert(host:find(identity)):set("azure.animator", "state", option == entry and "play" or "park")
                end
            end
'''
    end_loop = marker + "            end\n        end\n        selected = entry\n"
    text = replace_once(text, end_loop, marker + "            end\n" + change + "        end\n        selected = entry\n")
    path.write_text(text, encoding="utf-8", newline="\n")


def install_particles(room, level, manifest, camera):
    assets = room / "assets"
    interval, systems = read_samples(file_input(manifest["samples"]), max_retained=1024)
    mesh = file_input(manifest["mesh"])
    owners = {node["id"]: node for node in level["nodes"]}
    resources = {record["id"]: record["asset"] for record in level["resources"]}
    clocks, proof = {}, {}
    for spec in manifest["tracks"]:
        node = owners[spec["node"]]
        resource = assets / resources[node["resourceId"]].removeprefix("assets:/")
        if not resource.is_file() or digest(resource) != spec["baseSHA256"]:
            raise ValueError(f"Particle baseline differs: {resource}")
        samples = systems[spec["renderer"]]
        frames = []
        baseline = []
        for frame in samples["frames"]:
            mask = camera_sample_mask([row[2:5] for row in frame], [row[-1] for row in frame], camera)
            frames.append([row for row, use in zip(frame, mask, strict=True) if use])
            baseline.append(int(mask[:spec["baselineCap"]].sum()))
        peak = max(map(len, frames))
        if peak == 0 or peak > manifest["capacity"]:
            raise ValueError(f"Invalid viewport particle peak: {peak}")
        candidate = resource.with_suffix(".weather.glb")
        slots = bake_variant(mesh, candidate, frames, interval, 0, camera["position"], True)
        os.replace(candidate, resource)
        graph = assets / node["components"]["azure.animator"]["data"]["asset"].removeprefix("assets:/")
        data = json.loads(graph.read_bytes())
        source_state, = data["states"]
        if source_state != {"clip": 0, "loop": True, "name": "play"} or data["initial"] != "play":
            raise ValueError("Particle clock contract changed")
        data["states"].append({"clip": 0, "loop": False, "name": "park"})
        data["initial"] = node["components"]["azure.animator"]["data"]["state"] = "park"
        write(graph, data)
        clocks.setdefault(spec["case"], []).append(spec["node"])
        proof[spec["node"]] = {"resourceSHA256": digest(resource), "frames": len(frames), "interval": interval,
                               "viewportPeak": peak, "viewportSamples": sum(map(len, frames)),
                               "priorViewportPeak": max(baseline), "priorViewportSamples": sum(baseline),
                               "sourcePeak": max(samples["sourceCounts"]), "slots": slots}
    clock_window(assets / manifest["windowScript"], clocks)
    return proof


def registered_fog(level, spec):
    reference = json.loads(file_input(spec["cameraLevel"]).read_bytes())
    camera_id = spec["cameraNode"]
    (source,) = (node for node in reference["nodes"] if node["id"] == camera_id)
    (camera,) = (node for node in level["nodes"] if node["id"] == camera_id)
    for kind in ("azure.transform", "azure.camera"):
        camera["components"][kind] = source["components"][kind]
    binding = reference["viewFog"]
    binding["activationNode"] = spec["activationNode"]
    level["viewFog"] = binding
    return {"bindingSHA256": spec["cameraLevel"]["sha256"], "cameraNode": camera_id,
            "activationNode": binding["activationNode"], "fogAsset": binding["asset"]}


def install(room, manifest):
    level_path = room / manifest["level"]
    before = digest(level_path)
    if before != manifest["levelSHA256"] or level_path.stat().st_nlink != 1:
        raise ValueError("Weather assembly needs an independent locked level")
    level = json.loads(level_path.read_bytes())
    sky = install_panorama(room, level, manifest)
    particles = install_particles(room, level, manifest["particles"], manifest["camera"])
    fog = registered_fog(level, manifest["viewFog"]) if "viewFog" in manifest else None
    write(level_path, level)
    update_ui_receipts(room, levelSHA256=(before, digest(level_path)))
    result = {"panoramas": sky, "particles": particles, "viewFog": fog, "levelSHA256": digest(level_path)}
    write(room / "weather-assembly-receipt.json", result)
    return result
