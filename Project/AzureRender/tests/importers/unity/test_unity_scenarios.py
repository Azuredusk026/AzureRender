"""Portable lighting variants and direct prefab references on the public Gallery mesh."""
from pathlib import Path
import shutil
import struct
import tempfile
from types import SimpleNamespace
import unittest

import numpy as np
import yaml
from PIL import Image

from test_unity_import import HERE, read
from test_unity_rigs import write_unity
from compile import compile_project
from unity_mesh import Model
from unity_scenarios import Scenarios, uv_stream


class ScenarioFixture:
    def __init__(self, root):
        self.root = Path(root)
        self.assets = self.root / "source/Assets"
        shutil.copytree(HERE / "fixture/Assets", self.assets)
        self.variants = []
        self.rows = []
        for i, guid in enumerate(("8c1840eb7c42591eaeba5719540c7027", "05112f443ae7506cb96263840d36c487")):
            cube = self.assets / f"Sky-{i}.png"
            cube_guid = ("57", "69")[i]*16
            Image.new("RGB", (8, 48), ((180, 80, 24), (24, 80, 180))[i]).save(cube)
            cube.with_suffix(".png.meta").write_text(
                f"guid: {cube_guid}\nTextureImporter:\n  textureShape: 2\n  generateCubemap: 5\n  sRGBTexture: 0\n")
            row = {"objectId": "target", "lightmapIndex": 0,
                   "lightmapScaleOffset": {"x": .5, "y": .75, "z": .25, "w": .1}}
            self.rows.append(row)
            lighting = {"lightmapName": ("Warm", "Cool")[i],
                        "rendererDatas": [row, {"objectId": "unlit", "lightmapIndex": 65534}],
                        "lightmapsLight": [{"fileID": 2800000, "guid": guid}],
                        "skyboxReflectionTexture": [{"fileID": 8900000, "guid": cube_guid}],
                        "lightProbes": [{"coefficients": [i+.25] + [0]*26} for _ in range(8)],
                        "environmentSettings": {"skyColor": {"r": .75, "g": .25, "b": i+1}, "intensityMultiplier": .5}}
            self.variants.append({"sceneLightingData": lighting})
        self.target = {"fileID": 4, "guid": "89e0e640706e566894586c35d33e83d2", "type": 2}
        self.scene = (self.assets/"Gallery.unity").read_text()

    def compile(self, strict=True, name="out"):
        entries = []
        for i, data in enumerate(self.variants):
            guid = ("a", "b")[i]*32
            path = self.assets/f"Lighting-{i}.asset"
            write_unity(path, (114, 11400000, "MonoBehaviour", data))
            path.with_suffix(".asset.meta").write_text("guid: "+guid+"\n")
            entries.append({"lightingData": {"fileID": 11400000, "guid": guid}, "startValue": i, "blendingIndex": i})
        script = self.assets/"controller.asset"
        write_unity(script, (114, 11400000, "MonoBehaviour", {"scenarioName": "Exhibition", "blendableLightmaps": entries}))
        script.with_suffix(".asset.meta").write_text("guid: "+"c"*32+"\n")
        write_unity(self.assets/"Gallery.unity",
                    (114, 550, "MonoBehaviour", {"lightingScenario": {"fileID": 11400000, "guid": "c"*32},
                                               "choices": [self.target, self.target.copy()]}))
        scene = self.assets/"Gallery.unity"
        scene.write_text(self.scene+scene.read_text().split("\n", 2)[2])
        prefab = self.assets/"Signal.prefab"
        if "scriptId:" not in prefab.read_text():
            prefab.write_text(prefab.read_text()+"--- !u!114 &5\nMonoBehaviour:\n  m_GameObject: {fileID: 1}\n"
                              "  scriptId: target\n  objectRenderer: {fileID: 4}\n")
        output = self.root/name
        report = compile_project(self.assets.parent, "Assets/Gallery.unity", output, strict=strict)
        return output, report


class ScenarioTests(unittest.TestCase):
    def test_uv0_chart_collapsing_at_border_uses_only_that_variants_ambient(self):
        with tempfile.TemporaryDirectory() as tmp:
            fixture = ScenarioFixture(tmp)
            prefab = fixture.assets/"Signal.prefab"
            prefab.write_text(prefab.read_text().replace("m_LightmapIndex: 0", "m_LightmapIndex: 65535"))
            path = fixture.assets/"Panel.asset"
            mesh = yaml.safe_load(path.read_text().split("\n", 3)[3])["Mesh"]
            vertex = mesh["m_VertexData"]
            vertex["m_Channels"].pop()
            blob = bytes.fromhex(vertex["_typelessdata"])
            vertex["_typelessdata"] = b"".join(blob[i:i+32] for i in range(0, len(blob), 40)).hex()
            write_unity(path, (43, 4300000, "Mesh", mesh))
            fixture.rows[0]["lightmapScaleOffset"]["w"] = 1.25
            output, report = fixture.compile()
            variants = report["lightmapScenarios"][0]["variants"]
            for i, variant in enumerate(variants):
                row = variant["rendererDatas"][0]
                coverage = variant["coverage"]
                self.assertEqual(row["uvSource"], ("ambient-fallback", "uv0-clamp")[i])
                self.assertEqual(coverage["bound"], i)
                self.assertEqual(coverage.get("ambientFallback", 0), 1-i)
                self.assertEqual(coverage["unresolved"], 0)
                level = read(output/"assets"/variant["level"].split("/")[-1])
                self.assertIn("irradianceVolume", level)
                model = read(output/"assets"/level["resources"][0]["asset"].split("/")[-1])
                prim = model["meshes"][0]["primitives"][0]
                self.assertEqual("TEXCOORD_1" in prim["attributes"], bool(i))
                self.assertIn("TEXCOORD_0", prim["attributes"])
                self.assertEqual("azureLightmap" in model["materials"][0]["extras"], bool(i))

    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.fixture = ScenarioFixture(root.name)

    def test_two_native_levels_use_distinct_lightmaps_and_sh(self):
        output, report = self.fixture.compile()
        variants = report["lightmapScenarios"][0]["variants"]
        self.assertEqual([v["name"] for v in variants], ["Warm", "Cool"])
        grids, images = set(), set()
        for i, v in enumerate(variants):
            project = read(output/v["project"])
            self.assertEqual(project["startupScene"], v["level"])
            level = read(output/"assets"/v["level"].split("/")[-1])
            self.assertEqual(level["renderSettings"]["skyIntensity"], .5*(i+1))
            self.assertEqual(v["sampling"]["sourceProbes"], 8)
            grid = level["irradianceVolume"]["asset"]
            grids.add(grid)
            self.assertEqual((output/"assets"/grid.split("/")[-1]).read_bytes()[:8], b"AZIV0002")
            self.assertEqual(v["coverage"], {"rows": 2, "inactive": 1, "bound": 1, "unresolved": 0})
            model = read(output/"assets"/level["resources"][0]["asset"].split("/")[-1])
            surface = model["images"][0]["uri"]
            self.assertTrue(surface.startswith("image-"))
            self.assertTrue((output/"assets"/surface).is_file())
            binding = model["materials"][0]["extras"]["azureLightmap"]
            image = model["images"][model["textures"][binding["texture"]]["source"]]["uri"]
            self.assertEqual("assets:/"+image, v["textures"][0]["asset"])
            images.add(image)
            self.assertTrue((output/"assets"/image).exists())
        self.assertEqual((len(grids), len(images)), (2, 2))

    def test_prefab_component_resolves_after_relocation_and_is_not_spawned(self):
        output, report = self.fixture.compile()
        output = output.rename(output.with_name("moved"))
        self.assertEqual(len(report["externalPrefabs"]), 1)
        entry = report["externalPrefabs"][0]
        self.assertEqual(entry["targetKind"], "MeshRenderer")
        self.assertEqual(entry["fileID"], "4")
        self.assertTrue(entry["asset"].endswith(".azureprefab"))
        self.assertEqual([r["field"] for r in entry["references"]], ["choices[0]", "choices[1]"])
        prefab = read(output/"assets"/entry["asset"].split("/")[-1])
        self.assertIn(entry["targetNode"], [n["id"] for n in prefab["nodes"]])
        level = read(output/"assets/scene.azurelevel")
        self.assertEqual(len(level["resources"]), 1)
        self.assertNotEqual(prefab["resources"][0]["asset"], level["resources"][0]["asset"])
        self.assertTrue((output/"assets"/prefab["resources"][0]["asset"].split("/")[-1]).is_file())

    def test_each_project_uses_its_own_linear_environment(self):
        output, report = self.fixture.compile()
        for i, variant in enumerate(report["lightmapScenarios"][0]["variants"]):
            binding = read(output/variant["project"])["renderEnvironment"]
            self.assertEqual(binding, variant["renderEnvironment"])
            self.assertEqual(binding["schemaVersion"], 1)
            env = output/"assets"/binding["asset"].removeprefix("assets:/")
            data = env.read_bytes()
            self.assertEqual(struct.unpack_from("<8sIII", data), (b"AZENV001", 32, 16, 1))
            self.assertEqual(variant["skyboxReflectionTexture"]["layout"], "vertical-strip")
            self.assertEqual(variant["skyboxReflectionTexture"]["outputLayout"], "equirectangular")
            expected = [(180, 80, 24), (24, 80, 180)][i]
            pixels = np.frombuffer(data, dtype="<f2", offset=20).reshape(16, 32, 4)
            np.testing.assert_allclose(pixels, np.broadcast_to([*expected, 255], pixels.shape)/255, atol=.0004)
            self.assertIn(f"Assets/Sky-{i}.png", report["dependencies"])

    def test_global_panorama_preserves_poles_seam_and_unity_handedness(self):
        # Unity faces in +X, -X, +Y, -Y, +Z, -Z order. The world Z axis changes sign.
        colors = np.array([[230, 0, 0], [0, 220, 0], [0, 0, 210],
                           [220, 200, 0], [180, 0, 200], [0, 170, 160]], dtype=np.uint8)
        sky = np.repeat(np.repeat(colors[:, None], 8, axis=1), 8, axis=0)
        Image.fromarray(sky).save(self.fixture.assets/"Sky-0.png")
        output, _ = self.fixture.compile()
        entry = read(output/"project.azureproject")["renderEnvironment"]
        data = (output/"assets"/entry["asset"].removeprefix("assets:/")).read_bytes()
        self.assertEqual(struct.unpack_from("<8sIII", data), (b"AZENV001", 32, 16, 1))
        pixels = np.frombuffer(data, dtype="<f2", offset=20).reshape(16, 32, 4)
        np.testing.assert_allclose(pixels[8, [0, 8, 16, 24, 31], :3], colors[[1, 4, 0, 5, 1]]/255, atol=.0004)
        np.testing.assert_allclose(pixels[[0, 15], 16, :3], colors[[2, 3]]/255, atol=.0004)
        np.testing.assert_array_equal(pixels[..., 3], 1)

    def test_missing_sky_reference_keeps_only_the_authored_binding(self):
        self.fixture.variants[0]["sceneLightingData"]["skyboxReflectionTexture"] = [{"fileID": 0}]
        output, report = self.fixture.compile()
        first, second = report["lightmapScenarios"][0]["variants"]
        self.assertNotIn("renderEnvironment", read(output/first["project"]))
        self.assertIn("renderEnvironment", read(output/second["project"]))
        refs = self.fixture.variants[1]["sceneLightingData"]["skyboxReflectionTexture"]
        refs.append({"fileID": 8900000, "guid": "57"*16})
        with self.assertRaisesRegex(ValueError, "ambiguous-scenario-environment"):
            self.fixture.compile(name="multiple")

    def test_baked_variant_preserves_disabled_emission_and_portable_images(self):
        fixture = self.fixture
        material = fixture.assets / "Ochre.mat"
        material.write_text(material.read_text().replace(
            "    m_Floats:", "    m_Floats:\n    - _UseEmission: 0").replace(
            "    m_Colors:", "    m_Colors:\n    - _EmissionColor: {r: 4, g: 2, b: 1, a: 1}"))
        first, report = fixture.compile(name="first")
        second, repeat = fixture.compile(name="second")
        self.assertEqual(report["outputs"], repeat["outputs"])
        self.assertEqual((first/"unity-import.json").read_bytes(), (second/"unity-import.json").read_bytes())
        for v in report["lightmapScenarios"][0]["variants"]:
            level = read(first/"assets"/v["level"].split("/")[-1])
            model = read(first/"assets"/level["resources"][0]["asset"].split("/")[-1])
            self.assertNotIn("emissiveFactor", model["materials"][0])
            self.assertIn("azureLightmap", model["materials"][0]["extras"])
            for image in model["images"]:
                self.assertTrue((first/"assets"/image["uri"]).is_file())

    def test_invalid_prefab_id_is_rejected_atomically(self):
        self.fixture.target["fileID"] = 987
        with self.assertRaisesRegex(ValueError, "987"):
            self.fixture.compile()
        self.assertFalse((self.fixture.root/"out").exists())

    def test_prefab_asset_id_requires_a_resolvable_guid_and_single_root(self):
        fixture = self.fixture
        fixture.target["fileID"] = 100100000
        output, report = fixture.compile()
        entry, = report["externalPrefabs"]
        self.assertEqual(entry["targetKind"], "GameObject")
        nodes = read(output/"assets"/entry["asset"].split("/")[-1])["nodes"]
        self.assertEqual([n["id"] for n in nodes if not n.get("parentId")], [entry["targetNode"]])
        prefab = fixture.assets/"Signal.prefab"
        prefab.write_text(prefab.read_text() + "--- !u!1 &8\nGameObject:\n  m_Name: Extra\n"
                          "  m_Component:\n  - component: {fileID: 9}\n"
                          "--- !u!4 &9\nTransform:\n  m_GameObject: {fileID: 8}\n  m_Father: {fileID: 0}\n")
        with self.assertRaisesRegex(ValueError, "requires one root"):
            fixture.compile(name="ambiguous")
        fixture.target["guid"] = "9"*32
        with self.assertRaisesRegex(ValueError, "Unresolved Unity GUID"):
            fixture.compile(strict=False, name="missing")
        self.assertFalse((fixture.root/"missing").exists())

    def test_broken_scenario_identity_and_probe_count_are_reported(self):
        self.fixture.rows[1]["objectId"] = "nowhere"
        with self.assertRaisesRegex(ValueError, "unresolved-scenario-renderer"):
            self.fixture.compile()
        self.fixture.rows[1]["objectId"] = "target"
        self.fixture.variants[1]["sceneLightingData"]["lightProbes"].pop()
        with self.assertRaisesRegex(ValueError, "probe"):
            self.fixture.compile()

    def test_missing_atlas_does_not_borrow_another_variant(self):
        self.fixture.rows[0]["lightmapIndex"] = 1
        with self.assertRaisesRegex(ValueError, "scenario-atlas"):
            self.fixture.compile()

    def test_inline_atlas_is_a_real_png_after_relocation(self):
        asset = self.fixture.assets/"Palette.asset"
        write_unity(asset, (28, 2800000, "Texture2D", {"m_Width": 1, "m_Height": 1, "m_TextureFormat": 4,
                                                     "_typelessdata": "ff0000ff"}))
        asset.with_suffix(".asset.meta").write_text("guid: "+"f"*32+"\n")
        self.fixture.variants[0]["sceneLightingData"]["lightmapsLight"][0]["guid"] = "f"*32
        output, report = self.fixture.compile()
        variant = report["lightmapScenarios"][0]["variants"][0]
        path = output/"assets"/variant["textures"][0]["asset"].split("/")[-1]
        self.assertEqual(path.suffix, ".png")
        self.assertEqual(path.read_bytes()[:8], b"\x89PNG\r\n\x1a\n")

    def test_missing_secondary_uvs_keep_the_surface_coordinates_and_clamp_a_copy(self):
        model = Model()
        source = [[-.4, .5], [2., .75], [.9, -.25]]
        index = model.accessor(source, "VEC2")
        model.data["meshes"].append({"primitives": [{"attributes": {"TEXCOORD_0": index}}]})
        renderer = SimpleNamespace(data={})
        scenarios = Scenarios()
        row, st = {}, [.8, .5, .1, .1]
        scenarios.renderers[id(renderer)].append((None, row, "", st))
        self.assertTrue(scenarios.prepare_uvs(renderer, model))
        self.assertEqual(row["uvSource"], "uv0-clamp")
        self.assertEqual(st, [1, 1, 0, 0])
        np.testing.assert_allclose(uv_stream(model, index), source)
        atlas = uv_stream(model, scenarios.coordinates[id(row)][0])
        np.testing.assert_allclose(atlas, [[0, .35], [1, .475], [.82, 0]])

    def test_nested_prefab_reference_resolves_one_shared_definition(self):
        fixture = self.fixture
        prefab = fixture.assets/"Signal.prefab"
        child = fixture.assets/"Widget.prefab"
        child.with_suffix(".prefab.meta").write_text("guid: "+"e"*32+"\n")
        write_unity(child, (1, 101, "GameObject", {"m_Name": "Widget"}),
                    (224, 102, "RectTransform", {"m_GameObject": {"fileID": 101}, "m_Father": {"fileID": 0}}))
        nested = "{fileID: 102, guid: "+"e"*32+"}"
        prefab.write_text(prefab.read_text()+f"  extra: [{nested}, {nested}]\n")
        output, report = fixture.compile()
        self.assertEqual(len(list((output/"assets").glob("*.azureprefab"))), 2)
        parent = next(r for r in report["externalPrefabs"] if r["targetKind"] == "MeshRenderer")
        child_ref = read(output/"assets"/parent["asset"].split("/")[-1])["externalPrefabs"][0]
        self.assertEqual(child_ref["targetKind"], "RectTransform")
        self.assertEqual(len(child_ref["references"]), 2)
        self.assertEqual(child_ref["asset"], next(r["asset"] for r in report["externalPrefabs"]
                                                  if r["targetKind"] == "RectTransform"))

    def test_static_batch_transforms_are_relative_to_the_source_bake(self):
        fixture = self.fixture
        prefab = fixture.assets/"Signal.prefab"
        prefab.write_text(prefab.read_text()+"  m_StaticBatchInfo: {firstSubMesh: 0, subMeshCount: 1}\n")
        fixture.scene += ("--- !u!1120 &1120\nLightingDataAsset:\n  m_LightmappedRendererDataIDs:\n"
                          "  - {targetObject: 4, targetPrefab: 40}\n  m_LightmappedRendererData:\n"
                          "  - lightmapIndex: 0\n    lightmapST: {x: 0.8, y: 0.9, z: 0.1, w: 0.05}\n")
        fixture.rows[1]["lightmapScaleOffset"] = {"x": .4, "y": .45, "z": .15, "w": .225}
        output, report = fixture.compile()
        for i, variant in enumerate(report["lightmapScenarios"][0]["variants"]):
            self.assertEqual(variant["rendererDatas"][0]["uvSource"], "batch-remap")
            level = read(output/"assets"/variant["level"].split("/")[-1])
            model = read(output/"assets"/level["resources"][0]["asset"].split("/")[-1])
            st = model["materials"][0]["extras"]["azureLightmap"]["scaleOffset"]
            expected = [.625, .75/.9, .1875, .15-.05*.75/.9] if i == 0 else [.5, .5, .1, .3]
            np.testing.assert_allclose(st, expected)

    def test_prefab_cycle_and_duplicate_renderer_are_rejected(self):
        fixture = self.fixture
        fixture.variants[0]["sceneLightingData"]["rendererDatas"].append(fixture.rows[0].copy())
        with self.assertRaisesRegex(ValueError, "Duplicate renderer"):
            fixture.compile()
        fixture.variants[0]["sceneLightingData"]["rendererDatas"].pop()
        prefab = fixture.assets/"Signal.prefab"
        prefab.write_text(prefab.read_text()+"  nested: {fileID: 4, guid: "+fixture.target["guid"]+"}\n")
        with self.assertRaisesRegex(ValueError, "Cyclic external prefab"):
            fixture.compile()
        self.assertFalse((fixture.root/"out").exists())
