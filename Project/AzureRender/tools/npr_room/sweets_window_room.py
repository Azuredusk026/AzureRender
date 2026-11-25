"""Mount ValentineSweets mesh particles and the original scenario condition in the playable room."""
import argparse
import json
import math
from pathlib import Path
import shutil
import tempfile
from uuid import NAMESPACE_URL, uuid5

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.birthday_story_room import EXAMPLES
from tools.npr_room.build_city_window import verified_path
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.skinned_mesh_export import UnityScene
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.window_scene_inventory import ROOM_SCENE


def load(path):
    return json.loads(path.read_bytes())


def curve(pair, convert=float):
    mode = pair["minMaxState"]
    if mode not in (0, 3):
        raise ValueError("Expected constant or two-constant source particle curve")
    return [convert(pair["minScalar"] if mode == 3 else pair["scalar"]), convert(pair["scalar"])]


def emitter(scene, row):
    transform = scene.read(row["transform"])
    obj = scene.read(transform["m_GameObject"]["fileID"])
    identity, = [c["component"]["fileID"] for c in obj["m_Component"]
                 if scene.documents[c["component"]["fileID"]][0] == 198]
    ps = scene.read(identity)
    initial, shape, spin = (ps[key] for key in ("InitialModule", "ShapeModule", "RotationModule"))
    if not (ps["prewarm"] and ps["looping"] and shape["type"] == 18 and initial["rotation3D"]
            and not initial["size3D"] and not shape["randomDirectionAmount"] and not shape["sphericalDirectionAmount"]
            and not shape["m_Scale"]["x"] and not shape["m_Scale"]["z"] and not initial["gravityModifier"]["scalar"]):
        raise ValueError(f"Unsupported source particle configuration: {identity}")
    position = [0, 0, 0]
    while transform:
        if list(transform["m_LocalRotation"].values()) != [0, 0, 0, 1] or list(transform["m_LocalScale"].values()) != [1, 1, 1]:
            raise ValueError("Expected untranslated axes for the sweets emitters")
        position = [value + transform["m_LocalPosition"][axis] for value, axis in zip(position, "xyz")]
        parent = transform["m_Father"]["fileID"]
        transform = scene.read(parent) if parent else None
    position[2] *= -1
    rotation = [curve(initial[key], math.degrees) for key in ("startRotationX", "startRotationY", "startRotation")]
    angular = [curve(spin[key], math.degrees) if spin["enabled"] else [0, 0] for key in ("x", "y", "curve")]
    return dict(position=position, height=shape["m_Scale"]["y"], life=initial["startLifetime"]["scalar"],
                size=curve(initial["startSize"]), rotation=rotation, spin=angular, speed=initial["startSpeed"]["scalar"],
                rate=ps["EmissionModule"]["rateOverTime"]["scalar"])


def material_mesh(mesh, material, images, source, output):
    doc, buf = parse_glb(mesh)
    props = material["properties"]
    tex = props["m_TexEnvs"]["_MainTex"]["m_Texture"]["guid"]
    if (digest(source / material["source"]) != material["sourceSHA256"]
            or props["m_TexEnvs"]["_EmissionMap"]["m_Texture"].get("guid")
            or props["m_Floats"]["_UseEmission"] != 1):
        raise ValueError("Expected the original solid emission and base color texture")
    binary = bytearray(buf[:doc["buffers"][0]["byteLength"]])
    binary.extend(bytes(-len(binary) % 4))
    slot = load(images / "image-catalog.json")["slots"][tex]
    png = verified_path(images, slot).read_bytes()
    index = len(doc["bufferViews"])
    doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(png)))
    binary.extend(png)
    doc["buffers"][0]["byteLength"] = len(binary)
    doc["images"] = [dict(bufferView=index, mimeType="image/png")]
    doc["textures"] = [dict(source=0)]
    color, glow = (props["m_Colors"][k] for k in ("_Color", "_EmissionColor"))
    binding, = doc["materials"]
    binding["pbrMetallicRoughness"] = dict(baseColorFactor=[color[k] for k in "rgba"], baseColorTexture=dict(index=0),
                                           metallicFactor=0, roughnessFactor=1)
    binding["emissiveFactor"] = [glow[k] * glow["a"] for k in "rgb"]
    write_glb(output, doc, bytes(binary))
    return slot["sha256"]


def stage(source, catalog, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a new independent room")
    locks = catalog / "source-lock"
    windows = load(locks / "window-scenes.json")
    if digest(source / ROOM_SCENE) != windows["roomSceneSHA256"]:
        raise ValueError("Unexpected RoomScene")
    scene = UnityScene(source / ROOM_SCENE)
    case = windows["cases"]["22"]
    assert case["name"] == "ValentineSweets"
    rule = load(locks / "unlock-catalog.json")["environment"][case["name"]]
    mesh_root, images = catalog / "static-mesh-catalog", catalog / "image-catalog"
    meshes = load(mesh_root / "mesh-catalog.json")["slots"]
    materials = load(locks / "material-catalog.json")["slots"]
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        project = Path(temp) / "room"
        shutil.copytree(room, project, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        assets = project / "assets"
        level = load(assets / "room.azurelevel")
        emitters, inputs = [], []
        for row in case["renderers"]:
            assert row["enabled"] and row["activeWhenSelected"] and row["kind"] == "particle"
            cfg = emitter(scene, row)
            mat, = row["materials"]
            surface = materials[mat["guid"]]
            variants = []
            for mesh in row["meshes"]:
                shape = meshes[mesh["guid"]]
                key = "sweets-" + mesh["guid"] + "-" + mat["guid"]
                path = assets / (key + ".glb")
                if not path.exists():
                    material_mesh(verified_path(mesh_root, shape), surface, images, source, path)
                    write(Path(str(path)+".azmeta"), dict(schemaVersion=1, id=str(uuid5(NAMESPACE_URL, "azurerender/"+key)), dependencies=[], settings={}))
                    level["resources"].append(dict(id=key, asset="assets:/"+path.name))
                variants.append(key)
            cfg["nodes"] = []
            for i in range(math.ceil(cfg["rate"] * cfg["life"])):
                nodes = []
                for variant, key in enumerate(variants):
                    node = f"sweets-{row['transform']}-{i}-{variant}"
                    level["nodes"].append(dict(id=node, name=row["name"], resourceId=key, components={
                        "azure.renderable": dict(type="azure.renderable", version=1, data=dict(visible=False)),
                        "azure.transform": dict(type="azure.transform", version=1, data=dict(translation=cfg["position"],
                                                rotation=[0, 0, 0], scale=[1, 1, 1]))}))
                    nodes.append(node)
                cfg["nodes"].append(nodes)
            emitters.append(cfg)
            inputs.append(dict(renderer=row["component"], nodes=cfg["nodes"], meshes=[m["guid"] for m in row["meshes"]],
                               material=mat["guid"], models={key:digest(assets/(key+".glb")) for key in variants}))
        write(assets / "room.azurelevel", level)
        story = load(locks / "story-inventory.json")
        label, = [r for r in story["localization"] if r["ID"] == "ui_enviroment_valentineSweets_01"]
        lang = load(room / "language-receipt.json")
        labels = [label[k] for k in sorted(lang["languages"], key=lang["languages"].get)]
        anchor = "function init()"
        script = assets / "ambient.lua"
        text = script.read_text(encoding="utf-8")
        assert text.count(anchor) == 1 and text.count("function update()") == 1
        config = [rule["policy"],rule["scenario"],rule["expires"],case["name"]]
        prefix = "\n".join(((EXAMPLES/"room-window.lua").read_text(encoding="utf-8"),
                           (EXAMPLES/"sweets-window.lua").read_text(encoding="utf-8"),
                           "local sweetsConfig = "+lua_value(emitters), "local sweetsLabels = "+lua_value(labels),
                           "environment_access.ValentineSweets = "+lua_value(config), "local sweets, sweetsWindow"))
        text = text.replace(anchor, prefix+"\n"+anchor)
        before = "if new_ambient_access then access = new_ambient_access() end"
        assert text.count(before) == 1
        text = text.replace(before,before+'''
    sweets = new_sweets_particles(self, sweetsConfig)
    sweetsWindow = new_room_window(self, "ValentineSweets", function(value) sweets:show(value) end,
        function() return access:state("ValentineSweets") == "open" end, function() return false end)''')
        text = text.replace("function update()",'''function update(dt)
    sweets:update(dt)
    if self:pressed("ambient-toggle") or self:pressed("sweets-window") then
        access:refresh()
        local status = access:state("ValentineSweets")
        self:ui_visible("sweets-window", status ~= "expired")
        if status == "open" and self:pressed("sweets-window") then sweetsWindow:set(not sweetsWindow:active()) end
        local language = self:read_save("room-language")
        local index = type(language) == "table" and language[1] == 1 and language[2]
        self:ui_text("sweets-window", (sweetsLabels[index] or sweetsLabels[DEFAULT]) ..
            (status == "locked" and " 🔒" or (sweetsWindow:active() and " ✓" or "")))
    end'''.replace("DEFAULT",str(lang["default"])))
        script.write_text(text,encoding="utf-8",newline="\n")
        ui = assets/"timer.rml"
        tag = '<div id="ambient-panel" style="display: none;">'
        text = ui.read_text(encoding="utf-8")
        assert text.count(tag) == 1
        ui.write_text(text.replace(tag,tag+'\n<button id="sweets-window" data-action="sweets-window"></button>'),encoding="utf-8",newline="\n")
        descriptor = load(project/"project.azureproject")
        descriptor["runtime"]["input"]["sweets-window"] = []
        write(project/"project.azureproject",descriptor)
        write(project/"sweets-window-receipt.json",dict(case=22, rule=rule, renderers=inputs, sceneSHA256=windows["roomSceneSHA256"]))
        publish_directory(project,output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("source","catalog","room","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    stage(**vars(parser.parse_args()))
