"""Mount captured rigid fixtures and their authored weather visibility."""

from base64 import b64decode
import copy
from hashlib import sha256
import json
import math
from pathlib import Path
import shutil
from uuid import NAMESPACE_URL, uuid5

from tools.npr_room.captured_accessories import captured_material
from tools.npr_room.glb_reference import reference_document
from tools.npr_room.original_room_registration import node_path, pose_rotation
from tools.npr_room.pbr_materials import staging_metadata, write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_chapters import lua_value


def transform(row):
    position = [row["position"][axis] * sign for axis, sign in zip("xyz", (1, 1, -1))]
    angles = pose_rotation(row["rotation"])
    scale = [row["scale"][axis] for axis in "xyz"]
    if not all(math.isfinite(value) for value in (*position, *angles, *scale)):
        raise ValueError("Captured fixture transform needs finite components")
    return {"type": "azure.transform", "version": 1,
            "data": {"translation": position, "rotation": angles, "scale": scale}}


def attach_fixture_variant(level, fixture, placement, captured):
    """Place a shared lamp resource on the captured transform of another weather."""
    nodes = {row["id"]: row for row in level["nodes"]}
    source, legacy = nodes[fixture], nodes[placement]
    identity = "source-fixture-" + uuid5(NAMESPACE_URL, fixture + ":" + captured["path"]).hex
    if identity in nodes or node_path(legacy, nodes) != captured["path"] or not source.get("resourceId"):
        raise ValueError("Captured fixture variant needs a new identity and its matching placement")
    node = copy.deepcopy(source)
    node.update(id=identity, parentId=legacy["parentId"])
    node["components"]["azure.transform"] = transform(captured)
    node["components"]["azure.renderable"]["data"]["visible"] = False
    level["nodes"].append(node)
    return identity


def fixtures(room, level, frame, image_catalog, spec):
    assets = room / "assets"
    panel = assets / "source-fixtures"
    panel.mkdir()
    images = json.loads(image_catalog.read_bytes())["slots"]
    rows = {row["path"]: row for row in frame["transforms"]}
    paths = [row["path"] for row in spec["fixtures"]]
    if len(paths) != len(set(paths)):
        raise ValueError("Repeated captured fixture path")
    nodes = {row["id"]: row for row in level["nodes"]}
    parents = {}
    for node in nodes.values():
        path = node_path(node, nodes)
        if path in rows:
            parents.setdefault(path, []).append(node["id"])
    gates, proofs = {}, []

    def mount_parent(path):
        candidates = parents.get(path, [])
        if candidates:
            if len(candidates) != 1:
                raise ValueError(f"Ambiguous fixture parent: {path}")
            return candidates[0]
        row = rows[path]
        parent = mount_parent(path.rsplit("/", 1)[0])
        identity = "source-fixture-anchor-" + uuid5(NAMESPACE_URL, path).hex
        level["nodes"].append({"id": identity, "name": path.rsplit("/", 1)[-1], "parentId": parent,
                               "components": {"azure.transform": transform(row)}})
        parents[path] = [identity]
        return identity

    for config in spec["fixtures"]:
        path = config["path"]
        matches = [row for row in frame["renderers"] if row["path"] == path and row["kind"] == "MeshRenderer"
                   and row["enabled"] and row["visible"]]
        if len(matches) != 1:
            raise ValueError(f"Expected one visible captured fixture: {path}")
        renderer, = matches
        legacy = nodes[config["legacy"]]
        mesh = (assets / config["mesh"]).resolve(strict=True)
        if not mesh.is_relative_to(assets.resolve()) or digest(mesh) != config["meshSHA256"]:
            raise ValueError(f"Fixture mesh identity differs: {path}")
        document = reference_document(mesh)
        if (len(document["meshes"]) != 1 or len(document["nodes"]) != 1
                or document["nodes"][0].get("mesh") != 0 or document["nodes"][0]["name"] != renderer["mesh"]
                or document.get("images") or document.get("skins") or document.get("animations")):
            raise ValueError(f"Expected a matching static fixture mesh: {path}")
        materials = renderer["materials"]
        count = len(document["materials"])
        if ([row["slot"] for row in materials] != list(range(count))
                or {row["material"] for row in document["meshes"][0]["primitives"]} != set(range(count))):
            raise ValueError(f"Captured fixture material slots differ: {path}")
        original = panel / mesh.name
        if not original.exists():
            shutil.copyfile(mesh, original)
            staging_metadata(original, uuid5(NAMESPACE_URL, "fixture-mesh:" + config["meshSHA256"]).hex, [],
                             retain_source_snapshot=False)
        slots = []
        for slot, material in enumerate(materials):
            bound = captured_material(document, material, images, image_catalog.parent,
                                      material["name"], allow_transparent=True)
            document["materials"][slot] = bound
            slots.append({"slot": slot, "name": material["name"], "shader": material["shader"],
                          "textures": {}, "emission": bound.get("emissiveFactor"),
                          "strength": bound.get("extensions", {}).get("KHR_materials_emissive_strength", {}).get(
                              "emissiveStrength", 1)})
        textures = {}
        for index, image in enumerate(document.get("images", [])):
            data = b64decode(image["uri"].split(",", 1)[1], validate=True)
            checksum = sha256(data).hexdigest()
            image_file = panel / (checksum + ".png")
            if not image_file.exists():
                image_file.write_bytes(data)
                staging_metadata(image_file, uuid5(NAMESPACE_URL, "fixture-image:" + checksum).hex, [],
                                 retain_source_snapshot=False)
            image["uri"] = image_file.name
            textures[index] = checksum
        for slot, material in zip(slots, document["materials"]):
            for name, binding in (("base", material["pbrMetallicRoughness"].get("baseColorTexture")),
                                  ("emission", material.get("emissiveTexture"))):
                if binding is not None:
                    slot["textures"][name] = textures[binding["index"]]
        token = uuid5(NAMESPACE_URL, "captured-fixture:" + path)
        path_out = panel / (token.hex + ".gltf")
        write(path_out, document)
        staging_metadata(path_out, token.hex, [], retain_source_snapshot=False)
        identity = "source-fixture-" + token.hex
        parent = mount_parent(path.rsplit("/", 1)[0])
        pose = transform(rows[path])
        renderable = copy.deepcopy(legacy["components"]["azure.renderable"])
        renderable["data"]["visible"] = False
        level["resources"].append({"id": identity, "asset": "assets:/" + path_out.relative_to(assets).as_posix()})
        level["nodes"].append({"id": identity, "resourceId": identity, "name": renderer["mesh"],
                               "parentId": parent, "components": {"azure.renderable": renderable,
                                                                 "azure.transform": pose}})
        gates[identity] = [spec["phase"]]
        gates[legacy["id"]] = config["legacyPhases"]
        proofs.append({"path": path, "node": identity, "parent": parent, "pose": pose["data"], "slots": slots,
                       "legacy": legacy["id"], "modelSHA256": digest(path_out), "meshSHA256": digest(original)})
    script = assets / spec["script"]
    text = script.read_text(encoding="utf-8")
    if text.count("local function selectSky(index)") != 1:
        raise ValueError("Missing the formal room phase selector")
    glue = '''
local capturedFixtures = PHASES
local selectSkyBeforeFixtures = selectSky
selectSky = function(index)
    selectSkyBeforeFixtures(index)
    for node, phases in pairs(capturedFixtures) do
        local visible = false
        for _, phase in ipairs(phases) do
            if phase == sequence[index] then visible = true end
        end
        assert(self:find(node)):set("azure.renderable", "visible", visible)
    end
end
'''
    script.write_text(text + glue.replace("PHASES", lua_value(gates)), encoding="utf-8", newline="\n")
    return {"fixtures": proofs, "gates": gates, "imageCatalogSHA256": digest(image_catalog)}
