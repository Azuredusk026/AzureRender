"""Run the public Unity importer contract through the same entry point as the CLI."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[2]
WORK = None
sys.path.insert(0, str(ENGINE / "tools/importers/unity"))
from audit import audit
from augment_package import augment_package
from compile import compile_project, normalize_sky_settings, normalize_transform_scale
from unity_mesh import euler


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def values(model, index):
    acc = model["accessors"][index]
    view = model["bufferViews"][acc["bufferView"]]
    data = base64.b64decode(model["buffers"][view["buffer"]]["uri"].split(",")[1])
    dtype = {5126: "<f4", 5125: "<u4", 5123: "<u2"}[acc["componentType"]]
    array = np.frombuffer(data[view["byteOffset"]:view["byteOffset"]+view["byteLength"]], dtype=dtype)
    return array.reshape(acc["count"], -1)


class UnityImportTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(dir=WORK)
        self.addCleanup(self.tmp.cleanup)
        self.path = Path(self.tmp.name)

    def compile(self, scene, name="out", source=HERE/"fixture", strict=True):
        output = self.path/name
        report = compile_project(source, "Assets/"+scene+".unity", output, strict)
        return output, read(output/"assets/scene.azurelevel"), report

    def test_hdr_ambient_sky_moves_peak_to_bounded_intensity(self):
        color, intensity = normalize_sky_settings([1.0, 2.0, 0.5], 0.75)
        self.assertEqual(color, [0.5, 1.0, 0.25])
        self.assertAlmostEqual(intensity, 1.5)

    def test_zero_transform_scale_is_clamped_for_engine_contract(self):
        self.assertEqual(normalize_transform_scale([0, -0.0001, 2]), [.001, -.001, 2.0])

    def test_renderable_prefab_and_environment(self):
        output, level, report = self.compile("Gallery")
        self.assertFalse(report["diagnostics"])
        self.assertEqual(read(output/"project.azureproject")["startupScene"], "assets:/scene.azurelevel")
        nodes = {n["id"]:n for n in level["nodes"]}
        instance = nodes["mesh-40-2"]
        self.assertEqual(nodes[instance["parentId"]]["components"]["azure.transform"]["data"]["translation"], [.25,0,0])
        camera = nodes["node-11"]["components"]
        self.assertEqual(camera["azure.transform"]["data"]["translation"], [0,0,4])
        self.assertEqual(camera["azure.camera"]["data"]["fieldOfView"], 48)
        self.assertEqual(level["lights"][0]["radius"], 7)
        settings = level["renderSettings"]
        self.assertEqual(level["irradianceVolume"]["version"], 2)
        self.assertAlmostEqual(settings["bloomStrength"], .3)
        self.assertEqual(settings["whiteBalance"], [8,-2])
        self.assertEqual(settings["toneCurve"], "aces")
        self.assertEqual(settings["exposure"], .25)
        self.assertEqual(settings["lutContribution"], .5)
        self.assertEqual(settings["bloomSoftKnee"], .27)
        self.assertEqual(settings["bloomScatter"], .63)
        self.assertEqual(settings["lensDispersion"], [.006,-.006])
        assets = output/"assets"
        self.assertTrue((assets/level["reflectionProbe"]["texture"].removeprefix("assets:/")).is_file())
        lut = (assets/settings["gradeLut"]["asset"].removeprefix("assets:/")).read_bytes()
        self.assertEqual(lut[:8], b"AZLUT001")
        offset = 12 + struct.unpack_from("<I", lut, 8)[0]
        np.testing.assert_allclose(np.frombuffer(lut[offset:],dtype="<f4").reshape(-1,4)[3], [1,0,1,1])
        sh = (assets/level["irradianceVolume"]["asset"].removeprefix("assets:/")).read_bytes()
        self.assertEqual(sh[:8], b"AZIV0002")
        self.assertEqual(len(sh), 36+8*128)
        np.testing.assert_allclose(struct.unpack_from("<4f", sh, 36), [0,0,-.04,.4])
        model = read(assets/report["bindings"][0]["mesh"])
        primitive = model["meshes"][0]["primitives"][0]
        np.testing.assert_equal(values(model,primitive["indices"]).ravel(), [0,1,2])
        np.testing.assert_allclose(values(model,primitive["attributes"]["TEXCOORD_1"]), [[0,1],[1,1],[.5,0]])
        mat = model["materials"][primitive["material"]]
        binding = mat["extras"]["azureLightmap"]
        np.testing.assert_allclose(binding["scaleOffset"], [.5,.75,.25,.15])
        self.assertEqual(model["textures"][binding["texture"]]["source"], 1)
        material_id = instance["materialSlots"][mat["extras"]["azureSlotId"]]
        material = assets/("material-"+material_id+".azurematerial")
        self.assertEqual(read(material.with_suffix(".azurematerial.azmeta"))["id"], material_id)
        self.assertEqual(read(material)["surface"]["materials"][0]["pbrMetallicRoughness"]["baseColorTexture"], {"index":0})
        for path, digest in report["outputs"].items():
            self.assertEqual(hashlib.sha256((output/path).read_bytes()).hexdigest(), digest)

    def test_runtime_config_publishes_default_material_profile_manifest(self):
        source = self.path / "profiled"
        shutil.copytree(HERE / "fixture", source)
        profile = self.path / "roomscene-materials.json"
        profile.write_text(json.dumps({"schemaVersion": 1, "rules": [{
            "class": "fabric",
            "material": {"guid": "5bf0fe632f705620b99cacdef21a0cc5", "fileID": "2100000"}
        }]}), encoding="utf-8")
        runtime = self.path / "runtime.json"
        runtime.write_text(json.dumps({"schemaVersion": 1, "materialProfiles": profile.name}), encoding="utf-8")
        output = self.path / "profiled-output"
        report = compile_project(source, "Assets/Gallery.unity", output, False, runtime_config=runtime)
        descriptor = report["materialProfiles"]
        self.assertEqual(descriptor["ruleCount"], 1)
        manifest = output / "assets" / "material-profiles" / profile.name
        self.assertEqual(manifest.read_bytes(), profile.read_bytes())
        adapters = read(output / "assets" / "runtime-adapters.azluadata")
        self.assertEqual(adapters["materialProfiles"], descriptor)
        material = read(output / "assets" / report["materials"][0]["asset"].removeprefix("assets:/"))
        self.assertEqual(material["surface"]["materials"][0]["extras"]["azureRenderMaterial"]["class"], "fabric")
        self.assertEqual(descriptor["sha256"], hashlib.sha256(profile.read_bytes()).hexdigest())

    def test_augment_publishes_project_flow_audio_and_master_data_contract(self):
        source = self.path / "flow"
        shutil.copytree(HERE / "fixture", source)
        runtime = self.path / "runtime.json"
        runtime.write_text(json.dumps({"schemaVersion": 1}), encoding="utf-8")
        output = self.path / "flow-output"
        compile_project(source, "Assets/Gallery.unity", output, False)
        augment_package(output, source, "Assets/Gallery.unity", runtime)
        adapters = read(output / "assets" / "runtime-adapters.azluadata")
        self.assertEqual(adapters["sceneFlow"]["source"], "assets:/project-data.azluadata")
        self.assertEqual(adapters["sceneFlow"]["startup"], "Gallery")
        self.assertEqual(adapters["audio"]["table"], "audio")
        self.assertEqual(adapters["masterData"]["table"], "masterData")
        self.assertTrue((output / "assets" / "project-data.azluadata").is_file())
        self.assertTrue((output / "assets" / "project-data-manifest.json").is_file())
        if adapters["uiState"] is not None:
            self.assertEqual(adapters["uiState"]["visibilityField"], "canvasGroupAlpha")
            self.assertEqual(adapters["uiState"]["actionField"], "action")
            self.assertEqual(adapters["uiState"]["controlCount"],
                             adapters["uiMounts"][0]["controlCount"] if adapters["uiMounts"] else 0)
        level = read(output / "assets" / "scene.azurelevel")
        mounts = [node for node in level["nodes"]
                  if "azure.game-ui" in node.get("components", {})]
        self.assertEqual(len(mounts), len(adapters["uiMounts"]))
        if mounts:
            self.assertEqual(mounts[0]["components"]["azure.game-ui"]["data"]["asset"],
                             adapters["uiMounts"][0]["rml"])

    def test_bind_skin_weights_and_graphs(self):
        output, level, report = self.compile("Mechanism")
        self.assertFalse(report["diagnostics"])
        graph = read(output/"assets/motion-51.json")
        self.assertEqual(graph["schemaVersion"],7)
        self.assertEqual(len(graph["graphLayers"]),4)
        self.assertEqual(graph["graphLayers"][0]["mask"], [{"path":"Indicator/Hinge","weight":.65}])
        self.assertEqual(graph["graphLayers"][2]["blendMode"], "additive")
        self.assertEqual(graph["graphLayers"][2]["morphChannels"],
                         [{"clip":0,"node":0,"targets":[0]},{"clip":1,"node":0,"targets":[0]}])
        event = graph["eventTracks"][0]["events"][0]
        self.assertEqual((event["seconds"],event["name"],event["data"],event["intParameter"]),(.35,"signalStep","pulse",2))
        self.assertEqual(event["objectReferenceParameter"],{"fileID":0})
        self.assertNotIn("eventTracks",graph["graphLayers"][0]["graph"])
        self.assertEqual(graph["transitions"][0]["conditions"], [{"parameter":"lift","op":"==","value":True}])
        self.assertAlmostEqual(graph["transitions"][0]["blendSeconds"],.2)
        model = read(output/"assets/mesh-51.gltf")
        self.assertEqual(model["skins"][0]["joints"], [1])
        np.testing.assert_equal(values(model,model["skins"][0]["inverseBindMatrices"]).reshape(4,4),np.eye(4))
        self.assertEqual(model["meshes"][0]["extras"]["targetNames"],["Pulse"])
        primitive = model["meshes"][0]["primitives"][0]
        np.testing.assert_allclose(values(model,primitive["targets"][0]["POSITION"])[2],[0,.3,0])
        for i, animation in enumerate(model["animations"]):
            self.assertEqual([ch["target"] for ch in animation["channels"]],
                             [{"node":1,"path":"translation"},{"node":0,"path":"weights"}])
            for sampler in animation["samplers"]:
                self.assertEqual(sampler["interpolation"],"CUBICSPLINE")
                np.testing.assert_equal(values(model,sampler["input"]).ravel(),[0,1])
            np.testing.assert_allclose(values(model,animation["samplers"][1]["output"]).ravel(),
                                       [0,0,0,0,.25 if i==0 else 1,0])
        visible = next(n for n in level["nodes"] if n.get("resourceId"))
        self.assertEqual(visible["components"]["azure.animator"]["data"]["asset"], "assets:/motion-51.json")

    def test_authored_tetrahedra_and_grid_validity(self):
        source = self.path/"source"
        shutil.copytree(HERE/"fixture", source)
        coords = [(0,0,0), (2,0,0), (0,2,0), (0,0,-2)]
        lines = ["%YAML 1.1", "%TAG !u! tag:unity3d.com,2011:", "--- !u!258 &25800000",
                 "LightProbes:", "  m_Data:", "    m_Positions:"]
        lines.extend(f"    - {{x: {x}, y: {y}, z: {z}}}" for x,y,z in coords)
        lines.extend(["    m_Tetrahedralization:", "      m_Tetrahedra:",
                      "      - {'indices[0]': 0, 'indices[1]': 1, 'indices[2]': 2, 'indices[3]': 3}",
                      "      - {'indices[0]': 0, 'indices[1]': 1, 'indices[2]': 2, 'indices[3]': -1}",
                      "  m_BakedCoefficients:"])
        for x,y,z in coords:
            lines.append("  - " + json.dumps([.2+.2*x+.3*y-.4*z]+[0]*26))
        (source/"Assets/Radiance.asset").write_text("\n".join(lines)+"\n")
        out, level, report = self.compile("Gallery", source=source)
        info = next(row["sampling"] for row in report["environment"] if row["type"]=="LightProbes")
        self.assertEqual((info["sourceProbes"], info["sourceTetrahedra"], info["finiteTetrahedra"]), (4,2,1))
        self.assertEqual(info["dimensions"], [5,5,5])
        self.assertEqual(info["validCells"], 35)
        entry = level["irradianceVolume"]["asset"].removeprefix("assets:/")
        cells = np.frombuffer((out/"assets"/entry).read_bytes(), dtype="<f4",offset=36).reshape(5,5,5,32)
        np.testing.assert_allclose(cells[1,1,1,[3,27]], [.65,1])
        np.testing.assert_allclose(cells[4,4,4,:], 0)

    def test_baked_renderer_table(self):
        root = self.path/"unity"
        shutil.copytree(HERE/"fixture",root)
        prefab = root/"Assets/Signal.prefab"
        prefab.write_text("\n".join(line for line in prefab.read_text().splitlines() if "m_Lightmap" not in line)+"\n")
        scene = root/"Assets/Gallery.unity"
        text = scene.read_text().replace("  m_Lightmaps:\n", "  m_LightingDataAsset: {fileID: 1120}\n"
            "--- !u!1120 &1120\nLightingDataAsset:\n  m_Lightmaps:\n")
        text += ("  m_LightmappedRendererDataIDs:\n  - {targetObject: 4, targetPrefab: 40}\n"
                 "  m_LightmappedRendererData:\n  - lightmapIndex: 0\n"
                 "    lightmapST: {x: 0.5, y: 0.5, z: 0.13, w: 0.17}\n    uvMesh: {fileID: 0}\n")
        scene.write_text(text)
        out,_,report = self.compile("Gallery",source=root)
        table = next(r["rendererTable"] for r in report["environment"] if r["type"]=="LightingDataAsset")
        self.assertEqual(table,{"rows":1,"applied":1})
        model = read(out/"assets"/report["bindings"][0]["mesh"])
        binding = model["materials"][0]["extras"]["azureLightmap"]
        np.testing.assert_allclose(binding["scaleOffset"],[.5,.5,.13,.33])
        scene.write_text(text.replace("lightmapIndex: 0","lightmapIndex: 3"))
        _,_,diagnostics = self.compile("Gallery","missing-atlas",root,strict=False)
        self.assertIn("renderer-table-atlas-missing",[d["reason"] for d in diagnostics["diagnostics"]])

    def test_lightmap_scenario_variants_and_direct_prefab_index(self):
        root = self.path / "scenario"
        shutil.copytree(HERE / "fixture", root)
        scenario_guid, texture_guid = "a" * 32, "b" * 32
        prefab_guid = next(line.split(":", 1)[1].strip() for line in
                           (root / "Assets/Signal.prefab.meta").read_text().splitlines()
                           if line.startswith("guid:"))
        shutil.copyfile(root / "Assets/Baked.png", root / "Assets/LightmapLight_day_0.png")
        (root / "Assets/LightmapLight_day_0.png.meta").write_text("guid: " + texture_guid + "\n")
        (root / "Assets/DayScenario.asset").write_text(
            "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
            "--- !u!114 &11400000\nMonoBehaviour:\n"
            "  m_Name: DayScenario\n  dataName: day\n"
            "  sceneLightingData:\n    lightmapName: day\n    rendererDatas:\n"
            "    - objectId: renderer-1\n      lightmapIndex: 0\n"
            "      lightmapScaleOffset: {x: 1, y: 1, z: 0, w: 0}\n")
        (root / "Assets/DayScenario.asset.meta").write_text("guid: " + scenario_guid + "\n")
        scene = root / "Assets/Gallery.unity"
        scene.write_text(scene.read_text() +
            "--- !u!157 &35\nLightmapSettings:\n"
            f"  m_ExternalPrefab: {{fileID: 100100000, guid: {prefab_guid}, type: 2}}\n"
            f"  sceneLightmapDatas:\n  - {{fileID: 11400000, guid: {scenario_guid}, type: 2}}\n")
        output, level, report = self.compile("Gallery", source=root)
        self.assertEqual(report["diagnostics"], [])
        self.assertEqual(len(report["lightmapScenarios"]), 1)
        variant = report["lightmapScenarios"][0]["variants"][0]
        self.assertEqual(variant["name"], "day")
        self.assertEqual(variant["rendererDatas"][0]["lightmapIndex"], 0)
        self.assertIsInstance(variant["rendererDatas"][0]["lightmapScaleOffset"]["x"], (int, float))
        self.assertEqual(len(variant["textures"]), 1)
        self.assertTrue((output / "assets" / variant["textures"][0]["asset"].removeprefix("assets:/")).is_file())
        self.assertEqual(len(report["externalPrefabs"]), 1)
        self.assertEqual(report["externalPrefabs"][0]["source"], "Assets/Signal.prefab")
        self.assertEqual(level["lightmapScenarios"], report["lightmapScenarios"])

    def test_mono_behaviour_lightmap_scenario_collects_blendable_variants(self):
        root = self.path / "scenario-component"
        shutil.copytree(HERE / "fixture", root)
        day_guid, scenario_guid = "a" * 32, "c" * 32
        (root / "Assets/DayScenario.asset").write_text(
            "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
            "--- !u!114 &11400000\nMonoBehaviour:\n"
            "  m_Name: RoomScene_day\n  dataName: day\n"
            "  sceneLightingData:\n    lightmapName: day\n    rendererDatas:\n"
            "    - objectId: renderer-1\n      lightmapIndex: 0\n"
            "      lightmapScaleOffset: {x: 1, y: 1, z: 0, w: 0}\n")
        (root / "Assets/DayScenario.asset.meta").write_text("guid: " + day_guid + "\n")
        (root / "Assets/Scenario.asset").write_text(
            "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
            "--- !u!114 &11400000\nMonoBehaviour:\n"
            "  m_Name: RoomScene_New Lightmap Scenario_1\n"
            "  scenarioName: RoomScene_New Lightmap Scenario_1\n"
            "  blendableLightmaps:\n"
            "  - blendingIndex: 0\n    startValue: 0\n"
            f"    lightingData: {{fileID: 11400000, guid: {day_guid}, type: 2}}\n")
        (root / "Assets/Scenario.asset.meta").write_text("guid: " + scenario_guid + "\n")
        scene = root / "Assets/Gallery.unity"
        scene.write_text(scene.read_text() +
            "--- !u!114 &35\nMonoBehaviour:\n"
            "  m_Name: ScenarioHost\n"
            f"  lightingScenario: {{fileID: 11400000, guid: {scenario_guid}, type: 2}}\n")
        _, level, report = self.compile("Gallery", source=root)
        self.assertEqual(report["diagnostics"], [])
        self.assertEqual(len(report["lightmapScenarios"]), 1)
        self.assertEqual(report["lightmapScenarios"][0]["variants"][0]["name"], "day")
        self.assertIsInstance(report["lightmapScenarios"][0]["variants"][0]["rendererDatas"], list)
        renderer_row = report["lightmapScenarios"][0]["variants"][0]["rendererDatas"][0]
        self.assertIsInstance(renderer_row["lightmapIndex"], int)
        self.assertIsInstance(renderer_row["lightmapScaleOffset"]["x"], int)
        self.assertEqual(level["lightmapScenarios"], report["lightmapScenarios"])

    def test_spatial_stack_preserves_priority_channels_and_handedness(self):
        source = self.path/"spatial"
        shutil.copytree(HERE/"fixture", source)
        scene = source/"Assets/Gallery.unity"
        data = scene.read_text()
        profile = data[data.index("--- !u!114 &32"):data.index("--- !u!215 &33")]
        data = data.replace("isGlobal: 1", "isGlobal: 0\n  blendDistance: 2.5").replace(
            "weight: 1", "weight: 0.75")
        data += profile.replace("&32", "&91").replace("priority: 0", "priority: 0.25")
        data += "--- !u!65 &92\nBoxCollider:\n  m_GameObject: {fileID: 30}\n" \
                "  m_Center: {x: 1, y: 2, z: 3}\n  m_Size: {x: 8, y: 6, z: 4}\n"
        scene.write_text(data)
        _, level, _ = self.compile("Gallery", source=source)
        stack = [n["components"]["azure.post-process"]["data"] for n in level["nodes"]
                 if "azure.post-process" in n["components"]]
        self.assertEqual(len(stack), 2)
        box, global_layer = stack
        self.assertEqual((box["shape"], box["center"], box["halfExtents"]), (1, [1, 2, -3], [4, 3, 2]))
        self.assertEqual((box["blendDistance"], box["weight"], box["exposureEv"]), (2.5, .75, .25))
        self.assertEqual(box["channelMask"] & 7, 3)
        self.assertEqual((box["toneMode"], box["whiteBalanceTint"]), (2, -2))
        self.assertLess(box["priority"], global_layer["priority"])
        self.assertNotIn("shape", global_layer)
        self.assertEqual(level["renderSettings"]["lutContribution"], 0)
        self.assertEqual(global_layer["lutContribution"], .5)
        scene.write_text(data.replace("!u!65", "!u!135").replace("BoxCollider", "SphereCollider")
                         .replace("m_Size: {x: 8, y: 6, z: 4}", "m_Radius: 1.25"))
        _, level, _ = self.compile("Gallery", "sphere", source)
        sphere = next(n for n in level["nodes"] if n["id"] == "volume-0")
        self.assertEqual(sphere["components"]["azure.post-process"]["data"]["radius"], 1.25)
        scene.write_text(data[:data.index("--- !u!65")])
        _, level, report = self.compile("Gallery", "missing", source, False)
        self.assertFalse(any("azure.post-process" in n["components"] for n in level["nodes"]))
        self.assertIn("local-volume-requires-one-enabled-box-or-sphere", str(report))

    def test_volume_trackballs_and_limits(self):
        source = self.path/"source"
        shutil.copytree(HERE/"fixture", source)
        profile = source/"Assets/Evening.asset"
        text = profile.read_text().replace("  - fileID: 8", "  - fileID: 8\n  - fileID: 9")
        text += ("--- !u!114 &9\nMonoBehaviour:\n"
                 "  m_EditorClassIdentifier: Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal.LiftGammaGain\n")
        for name,offset in [("lift",.1),("gamma",.2),("gain",.08)]:
            text += f"  {name}: {{m_OverrideState: 1, m_Value: {{x: 1, y: 1, z: 1, w: {offset}}}}}\n"
        profile.write_text(text)
        _, level, _ = self.compile("Gallery", source=source)
        settings = level["renderSettings"]
        lift,gamma,tint = (np.array(settings[k]) for k in ("gradeLift","gradeGamma","tint"))
        np.testing.assert_allclose(lift,.1,atol=1e-6)
        np.testing.assert_allclose(gamma,1.2,atol=1e-6)
        np.testing.assert_allclose(tint,1.2,atol=1e-6)
        np.testing.assert_allclose((.4*tint*(1-lift)+lift)**(1/gamma), (.4*1.08+.1)**(1/1.2), atol=1e-6)
        profile.write_text(text.replace("w: 0.08", "w: 3"))
        _, level, report = self.compile("Gallery", "clamped", source, strict=False)
        self.assertIn("trackball-native-range-clamped", [d["reason"] for d in report["diagnostics"]])
        self.assertEqual(level["renderSettings"]["tint"], [2,2,2])

    def test_repeat_and_relocate(self):
        out, _, first = self.compile("Mechanism", "first")
        root = self.path/"relocated-source"/"project"
        shutil.copytree(HERE/"fixture", root)
        _, _, second = self.compile("Mechanism", "second", root.parent)
        self.assertEqual(first,second)
        scene = root/"Assets/Mechanism.unity"
        scene.write_text(scene.read_text().replace("m_Name: Lamp", "m_Name: Fill lamp"))
        edited, _, _ = self.compile("Mechanism", "edited", root)
        self.assertEqual(read(edited/"project.azureproject")["id"], read(out/"project.azureproject")["id"])
        with self.assertRaisesRegex(ValueError,"already exists"):
            self.compile("Mechanism","first")
        self.assertTrue((out/"project.azureproject").is_file())
        with self.assertRaisesRegex(ValueError, "separate from source"):
            compile_project(root.parent, "Assets/Mechanism.unity", root.parent/"output")
        self.assertFalse((root.parent/"output").exists())

    def test_volume_script_identity_and_unmixed_lut(self):
        source = self.path/"source"
        assets = source/"Assets"
        shutil.copytree(HERE/"fixture", source)
        # The DLL stand-in is data only. A script reference uses the assembly GUID and public class fileID.
        guid = "123456789abcdef0123456789abcdef0"
        assembly = assets/"Unity.RenderPipelines.Universal.Runtime.dll"
        assembly.write_bytes(b"fixture")
        assembly.with_suffix(".dll.meta").write_text(f"fileFormatVersion: 2\nguid: {guid}\n")
        profile = assets/"Evening.asset"
        profile.write_text(profile.read_text().replace(
            "m_EditorClassIdentifier: Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal.Bloom",
            f"m_Script: {{fileID: 464656391, guid: {guid}, type: 3}}").replace(
            "m_Name: Bloom", "m_Name: Custom display name"))
        scene = assets/"Gallery.unity"
        scene.write_text(scene.read_text().replace("  weight: 1", "  weight: 0.5"))
        lut_path = assets/"Grade.png"
        with Image.open(lut_path) as im:
            pixels = im.convert("RGB")
        pixels.putpixel((0, 1), (255, 64, 16))
        pixels.save(lut_path)
        out, level, _ = self.compile("Gallery", source=source)
        settings = level["renderSettings"]
        self.assertAlmostEqual(settings["bloomStrength"], .15)
        self.assertAlmostEqual(settings["lutContribution"], .25)
        lut = (out/"assets"/settings["gradeLut"]["asset"].removeprefix("assets:/")).read_bytes()
        offset = 12 + struct.unpack_from("<I", lut, 8)[0]
        np.testing.assert_allclose(struct.unpack_from("<4f", lut, offset), [1,64/255,16/255,1])
        self.assertEqual(audit(source)["references"]["uniqueExternalPairs"]["renderPipelineScriptConventionMatched"], 1)
        profile.write_text(profile.read_text().replace("464656391", "464656392").replace("Custom display name", "Bloom"))
        _, level, report = self.compile("Gallery", "unknown", source, strict=False)
        self.assertNotIn("bloomStrength", level["renderSettings"])
        self.assertIn("unresolved-volume-effect-type", [d["reason"] for d in report["diagnostics"]])

    def test_diagnostics_and_transaction(self):
        source = self.path/"source"
        shutil.copytree(HERE/"fixture", source)
        path = source/"Assets/Ochre.mat"
        path.write_text(path.read_text().replace("    m_Floats:", "    m_Floats:\n    - _CustomToonBias: 1"))
        with self.assertRaisesRegex(ValueError,"_CustomToonBias"):
            self.compile("Gallery",source=source)
        self.assertFalse((self.path/"out").exists())
        _, _, result = self.compile("Gallery",source=source,strict=False)
        self.assertTrue(any(d["field"]=="_CustomToonBias" for d in result["diagnostics"]))
        self.assertLess(result["materials"][0]["mappedCount"],result["materials"][0]["properties"])
        other = self.path/"bad"
        shutil.copytree(HERE/"fixture",other)
        (other/"Assets/Panel.asset.meta").unlink()
        with self.assertRaisesRegex(ValueError,"Unresolved Unity GUID"):
            self.compile("Gallery","missing",other)
        self.assertFalse((self.path/"missing").exists())

    def test_renderer_shadow_switch_is_local_to_each_exported_primitive(self):
        root = self.path / "shadow-switch"
        shutil.copytree(HERE / "fixture", root)
        prefab = root / "Assets/Signal.prefab"
        source = prefab.read_text()
        for mode in (0, 1, 2):
            with self.subTest(mode=mode):
                prefab.write_text(source.replace("MeshRenderer:\n", f"MeshRenderer:\n  m_CastShadows: {mode}\n"))
                output, _, report = self.compile("Gallery", name=f"cast-{mode}", source=root)
                model = read(output / "assets" / report["bindings"][0]["mesh"])
                primitives = model["meshes"][0]["primitives"]
                self.assertTrue(primitives)
                for primitive in primitives:
                    self.assertIs(primitive.get("extras", {}).get("azureCastShadows", True), mode != 0)

    def test_embedded_mesh_and_prefab_component_removal(self):
        root = self.path/"embedded"
        shutil.copytree(HERE/"fixture",root)
        prefab = root/"Assets/Signal.prefab"
        mesh = root/"Assets/Panel.asset"
        payload = prefab.read_text()
        begin = payload.index("  m_Mesh:")
        end = payload.index("--- !u!",begin)
        payload = payload[:begin]+"  m_Mesh: {fileID: 4300000}\n"+payload[end:]
        payload += mesh.read_text()[mesh.read_text().index("--- !u!"):]
        payload += """--- !u!108 &9
Light:
  m_GameObject: {fileID: 1}
  m_Type: 2
  m_Range: 4
"""
        prefab.write_text(payload)
        scene = root/"Assets/Gallery.unity"
        scene.write_text(scene.read_text().replace("    m_Modifications:", "    m_RemovedComponents:\n    - {fileID: 9}\n    m_Modifications:"))
        _, level, report = self.compile("Gallery",source=root)
        self.assertEqual(len(level["lights"]),1)
        self.assertEqual(report["bindings"][0]["source"],"Assets/Signal.prefab")
        self.assertNotIn("Assets/Panel.asset",report["dependencies"])

    def test_independent_transform_component_keys(self):
        root = self.path/"scalar-curves"
        shutil.copytree(HERE/"fixture",root)
        asset = root/"Assets/Lift.anim"
        import yaml
        prefix, body = asset.read_text().split("AnimationClip:",1)
        data = yaml.safe_load("AnimationClip:"+body)["AnimationClip"]
        del data["m_PositionCurves"]
        for axis, points in (("x",[(0,1),(1,2)]),("z",[(.5,2),(1,4)])):
            data["m_FloatCurves"].append({"path":"Hinge","classID":4,"attribute":"m_LocalPosition."+axis,
                "curve":{"m_Curve":[{"time":t,"value":v,"inSlope":0,"outSlope":0} for t,v in points]}})
        asset.write_text(prefix+yaml.safe_dump({"AnimationClip":data},sort_keys=False))
        output, _, _ = self.compile("Mechanism",source=root)
        model = read(output/"assets/mesh-51.gltf")
        sampler = model["animations"][1]["samplers"][0]
        np.testing.assert_allclose(values(model,sampler["input"]).ravel(),[0,.5,1])
        keys = values(model,sampler["output"])
        np.testing.assert_allclose(keys[[1,4,7]],[[1,0,-2],[1.5,0,-2],[2,0,-4]])
        np.testing.assert_allclose(keys[5],[1.5,0,0])

    def test_authored_euler_revolution_and_mixed_hold(self):
        import yaml
        root = self.path/"euler"
        shutil.copytree(HERE/"fixture",root)
        asset = root/"Assets/Lift.anim"
        prefix,body = asset.read_text().split("AnimationClip:",1)
        data = yaml.safe_load("AnimationClip:"+body)["AnimationClip"]
        def vec(x=0,y=0,z=0):
            return dict(x=x,y=y,z=z)
        points = data["m_PositionCurves"][0]["curve"]["m_Curve"]
        points[:] = [{"time":0,"value":vec(),"inSlope":vec(),"outSlope":vec(x=".inf",y=1)},
                     {"time":.5,"value":vec(x=1,y=.5),"inSlope":vec(y=1),"outSlope":vec(x=2,y=1)},
                     {"time":1,"value":vec(x=2,y=1),"inSlope":vec(x=2,y=1),"outSlope":vec()}]
        data["m_EulerCurves"] = [{"path":"Hinge","curve":{"m_RotationOrder":4,"m_Curve":[
            {"time":0,"value":vec(),"inSlope":vec(),"outSlope":vec(y=720)},
            {"time":1,"value":vec(y=720),"inSlope":vec(y=720),"outSlope":vec()}]}}]
        asset.write_text(prefix+yaml.safe_dump({"AnimationClip":data},sort_keys=False))
        output,_,_ = self.compile("Mechanism",source=root)
        model = read(output/"assets/mesh-51.gltf")
        anim = model["animations"][1]
        channels = {row["target"]["path"]:anim["samplers"][row["sampler"]] for row in anim["channels"]}
        tr = channels["translation"]
        times = values(model,tr["input"]).ravel()
        np.testing.assert_equal(times,[0,np.nextafter(np.float32(.5),np.float32(0)),.5,1])
        rows = values(model,tr["output"]).reshape(-1,3,3)
        np.testing.assert_allclose(rows[:,1,0],[0,0,1,2])
        np.testing.assert_allclose(rows[:,1,1],times)
        rot = channels["rotation"]
        self.assertEqual(rot["interpolation"],"LINEAR")
        times = values(model,rot["input"]).ravel()
        quats = values(model,rot["output"])
        expected = np.stack([np.zeros_like(times),-np.sin(np.pi*2*times),np.zeros_like(times),np.cos(np.pi*2*times)],axis=1)
        np.testing.assert_allclose(np.abs((expected*quats).sum(axis=1)),1,atol=2e-6)
        self.assertGreaterEqual(len(times),9)

    def test_input_boundaries_and_rollback(self):
        root = self.path/"source"
        shutil.copytree(HERE/"fixture",root)
        out = self.path/"aborted"
        with self.assertRaisesRegex(ValueError,"byte limit"):
            compile_project(root,"Assets/Gallery.unity",out,True,128)
        with self.assertRaisesRegex(ValueError,"escapes"):
            compile_project(root,"Assets/../../outside.unity",out)
        original = root/"Assets/Ochre.mat"
        shutil.copyfile(original,root/"Assets/Duplicate.mat")
        shutil.copyfile(original.with_suffix(".mat.meta"),root/"Assets/Duplicate.mat.meta")
        with self.assertRaisesRegex(ValueError,"Duplicate GUID"):
            compile_project(root,"Assets/Gallery.unity",out)
        self.assertFalse(out.exists())
        self.assertEqual(list(self.path.glob(".unity-import-*")),[])

    def test_nested_state_machine_entry(self):
        root = self.path/"nested"
        shutil.copytree(HERE/"fixture",root)
        controller = root/"Assets/Indicator.controller"
        text = controller.read_text().replace("  - m_State:\n      fileID: 112",
             "  m_ChildStateMachines:\n  - m_StateMachine: {fileID: 102}")
        text = text.replace("  m_DstState:\n    fileID: 112","  m_DstStateMachine: {fileID: 102}")
        text += """--- !u!1107 &102
AnimatorStateMachine:
  m_Name: Calibrate
  m_DefaultState: {fileID: 112}
  m_ChildStates:
  - m_State: {fileID: 112}
"""
        controller.write_text(text)
        output, _, _ = self.compile("Mechanism",source=root)
        graph = read(output/"assets/motion-51.json")
        self.assertEqual(graph["states"][1]["name"],"Calibrate/lift")
        self.assertEqual(graph["transitions"][0]["to"],"Calibrate/lift")

    def test_sparse_morph_channels_share_a_mesh_node(self):
        root = self.path/"morph"
        shutil.copytree(HERE/"fixture",root)
        mesh = root/"Assets/Hinge.asset"
        text = mesh.read_text()
        marker = "    fullWeights:"
        mesh.write_text(text.replace(marker,"    - name: Slide\n      frameIndex: 0\n      frameCount: 1\n"+marker))
        instance = root/"Assets/Mechanism.unity"
        instance.write_text(instance.read_text().replace("  m_BlendShapeWeights:\n  - 0", "  m_BlendShapeWeights:\n  - 0\n  - 40"))
        lift = root/"Assets/Lift.anim"
        lift.write_text(lift.read_text().replace("blendShape.Pulse","blendShape.Slide"))
        output, _, _ = self.compile("Mechanism",source=root)
        graph = read(output/"assets/motion-51.json")
        model = read(output/"assets/mesh-51.gltf")
        self.assertEqual(graph["graphLayers"][0]["morphChannels"],
                         [{"clip":0,"node":0,"targets":[0]},{"clip":1,"node":0,"targets":[1]}])
        sampler = model["animations"][0]["samplers"][1]
        np.testing.assert_allclose(values(model,sampler["output"]).ravel()[2:4],[0,.4])

    def test_read_only_audit_distinguishes_members_and_source_presence(self):
        root = self.path/"audit-source"
        shutil.copytree(HERE/"fixture",root)
        asset = root/"Assets/Mechanism.unity"
        source = asset.read_text()
        marker = "f310fc9cf1734aa490b80a71da4c72bb"
        asset.write_text(source.replace("m_Name: Indicator","m_Name: PrivateFixtureSentinel") +
                         f"  injectedMissing: {{fileID: 41, guid: {marker}, type: 2}}\n")
        before = {p.relative_to(root): hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob("*") if p.is_file()}
        result = audit(root)
        after = {p.relative_to(root): hashlib.sha256(p.read_bytes()).hexdigest() for p in root.rglob("*") if p.is_file()}
        self.assertEqual(before,after)
        self.assertNotIn("PrivateFixtureSentinel",json.dumps(result))
        self.assertNotIn(marker,json.dumps(result))
        refs = result["references"]["externalOccurrences"]
        self.assertEqual(refs["guidMissingFromAssets"],1)
        self.assertGreater(refs["textObjectVerified"],10)
        self.assertEqual(refs["importerClassConventionMatched"],4)
        self.assertEqual(result["structuralIndicators"]["meshesWithInlineIndices"],2)
        self.assertEqual(result["objectClasses"]["AnimationClip"],2)

    def test_exit_clock_and_target_offset(self):
        root = self.path/"timed"
        shutil.copytree(HERE/"fixture", root)
        control = root/"Assets/Indicator.controller"
        control.write_text(control.read_text().replace("m_HasExitTime: 0",
                           "m_HasExitTime: 1\n  m_ExitTime: 0.8\n  m_TransitionOffset: 0.25"))
        clip = root/"Assets/Hold.anim"
        clip.write_text(clip.read_text().replace("m_LoopTime: 1","m_LoopTime: 0"))
        output, _, _ = self.compile("Mechanism", source=root)
        graph = read(output/"assets/motion-51.json")
        self.assertEqual(graph["transitions"][0]["afterSeconds"],.8)
        self.assertEqual(graph["transitions"][0]["startSeconds"],.25)
        self.assertEqual(graph["graphLayers"][1]["graph"]["transitions"][0], graph["transitions"][0])
        clip.write_text(clip.read_text().replace("m_LoopTime: 0","m_LoopTime: 1"))
        output, _, _ = self.compile("Mechanism", "repeat", root)
        repeated = read(output/"assets/motion-51.json")
        for layer in [repeated, *(item["graph"] for item in repeated["graphLayers"])]:
            self.assertTrue(layer["transitions"][0]["repeatExit"])
            self.assertEqual(layer["transitions"][0]["afterSeconds"], .8)
            self.assertEqual(layer["states"][0]["duration"], 1)

    def test_unsupported_lightmap_combinations(self):
        root = self.path/"lightmap"
        shutil.copytree(HERE/"fixture", root)
        material = root/"Assets/Ochre.mat"
        original = material.read_text()
        material.write_text(original.replace("    m_Floats:", "    m_Floats:\n    - _Surface: 1"))
        for name, reason in (("blend", "lightmap-requires-opaque-generic-material"), ("range", "transformed-UV1-outside-atlas")):
            if name == "range":
                material.write_text(original)
                prefab = root/"Assets/Signal.prefab"
                prefab.write_text(prefab.read_text().replace("z: 0.25, w: 0.1", "z: 0.75, w: 0.1"))
            output, _, report = self.compile("Gallery", name, root, strict=False)
            self.assertIn(reason, [d["reason"] for d in report["diagnostics"]])
            model = read(output/"assets/mesh-40-2.gltf")
            self.assertNotIn("azureLightmap", model["materials"][0]["extras"])

    def test_reflection_rotation(self):
        # Compare to the runtime's T * Rx(-x) * Ry(y) * Rz(-z) convention.
        q = np.array([.21, -.35, .16, .8])
        q /= np.linalg.norm(q)
        x,y,z,w = q
        expected=np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],
                           [2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],
                           [2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
        angles = np.radians(euler(q))
        x,y,z = np.cos(angles)
        a,b,c = np.sin(angles)
        actual = np.array([[1,0,0],[0,x,a],[0,-a,x]]) @ np.array([[y,0,b],[0,1,0],[-b,0,y]]) @ np.array([[z,c,0],[-c,z,0],[0,0,1]])
        np.testing.assert_allclose(actual,expected,atol=1e-7)

    def test_probe_image_layout_diagnostic(self):
        root = self.path/"cube"
        shutil.copytree(HERE/"fixture",root)
        Image.new("RGB",(6,1),(127,127,127)).save(root/"Assets/Sky.png")
        _,level,report = self.compile("Gallery",source=root,strict=False)
        self.assertNotIn("reflectionProbe",level)
        self.assertIn("probe-image-requires-cubemap-layout-conversion",[d["reason"] for d in report["diagnostics"]])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--work-dir", type=Path, required=True)
    WORK = parser.parse_args().work_dir
    unittest.main(argv=[sys.argv[0]],verbosity=2)
