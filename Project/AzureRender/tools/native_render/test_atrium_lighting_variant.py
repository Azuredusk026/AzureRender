"""Check independent project generation, slot binding and light isolation."""
import copy
import json
from pathlib import Path
import tempfile
import unittest
import uuid

from native_render.atrium_lighting_variant import PROFILE, add_walkway_lights, install, read, variant


class WalkwayLightsTest(unittest.TestCase):
    def test_space_and_receivers(self):
        profile = read(PROFILE.with_name("atrium-walkway.json"))
        for scene in ({"nodes": []}, {"nodes": [{"id": "actor"}], "lights": [{"id": "key"}]}):
            before = copy.deepcopy(scene)
            add_walkway_lights(scene, profile)
            self.assertEqual(len(scene["nodes"]), len(before["nodes"]) + len(profile["points"]))
            for light, node in zip(scene["lights"][-8:], scene["nodes"][-8:]):
                self.assertEqual(node["id"], light["nodeId"])
                self.assertFalse(node.get("parentId"))
                self.assertTrue(light["shape"]["receivers"]["characters"])
                self.assertTrue(light["shape"]["receivers"]["surfaces"])
            with self.assertRaises(ValueError):
                add_walkway_lights(scene, profile)

    def test_invalid_profile_leaves_scene_intact(self):
        for change in ({"position": [0, 1]}, {"position": [0, 0, float("inf")]},
                       {"id": "actor"}, {"radius": 0}, {"color": [1, 1, -1]}, {"specularScale": 2}):
            profile = read(PROFILE.with_name("atrium-walkway.json"))
            profile["points"][-1].update(change)
            scene = {"nodes": [{"id": "actor"}]}
            with self.assertRaises(ValueError):
                add_walkway_lights(scene, profile)
            self.assertEqual(scene, {"nodes": [{"id": "actor"}]})


class VariantTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.project = Path(work.name)
        self.profile = read(PROFILE)
        materials = self.project / "assets/linear-display-materials"
        materials.mkdir(parents=True)
        (self.project / "scene").mkdir()
        self.source = self.project / "scene/playable.azurelevel"
        self.write(self.project / "playable.azureproject", {"mounts": [{"name": "stage", "path": "scene"}], "startupScene": "stage:/playable.azurelevel"})
        slots = {}
        for name in self.profile["materials"]:
            key = "name:" + name
            slots[key] = str(uuid.uuid4())
            self.write(materials / (name + ".azmeta"), {"id": slots[key], "dependencies": ["shared"]})
            fields = {"class": "fabric", "nprDiffuse": {"lighting": {"ambientColor": [1, 1, 1]}},
                      "specularInput": {"scale": .56}}
            material = {"name": name, "extras": {"azureRenderMaterial": fields}}
            self.write(materials / name, {"surface": {"materials": [material]}})
        fill = {"nodeId": "fill", "id": self.profile["fill"]["id"], "shape": {"type": "directional",
            "receivers": {"surfaces": False, "characters": True}, "specularScale": .07}}
        self.scene = {"renderSettings": {"exposure": 0}, "lights": [fill, {"id": "rim"}],
                      "nodes": [{"id": "cloth", "materialSlots": slots}, {"id": "floor", "components": {"azure.rigid-body": {}}},
                                {"id": "fill", "components": {"azure.transform": {}}}]}
        self.write(self.source, self.scene)

    @staticmethod
    def write(path, data):
        path.write_text(json.dumps(data), encoding="utf-8")

    def test_additive_and_repeatable(self):
        files = variant(self.project, self.profile)
        self.assertEqual(files, variant(self.project, self.profile))
        install(self.project)
        self.assertEqual(read(self.source), self.scene)
        self.assertEqual(read(self.project / "playable.azureproject")["startupScene"], "stage:/playable.azurelevel")
        desc = read(self.project / "neutral.azureproject")
        self.assertEqual(desc["startupScene"], "stage:/playable.azurelevel")
        self.assertEqual(desc["mounts"], [{"name": "stage", "path": "neutral"}])
        scene = read(self.project / "neutral/playable.azurelevel")
        self.assertEqual(scene["lights"][1], self.scene["lights"][1])
        self.assertEqual(scene["lights"][0]["shape"], self.scene["lights"][0]["shape"])
        self.assertEqual(scene["nodes"][1], self.scene["nodes"][1])
        self.assertEqual(scene["lights"][-1]["shape"]["direction"], [.36, -.48, .8])
        self.assertFalse(scene["lights"][-1]["shape"]["receivers"]["surfaces"])
        self.assertTrue(scene["lights"][-1]["shape"]["receivers"]["characters"])
        for name in self.profile["materials"]:
            path = self.project / "neutral" / name
            meta = read(path.with_name(name + ".azmeta"))
            self.assertEqual(meta["dependencies"], ["shared"])
            self.assertEqual(scene["nodes"][0]["materialSlots"]["name:" + name], meta["id"])
            self.assertNotEqual(meta["id"], self.scene["nodes"][0]["materialSlots"]["name:" + name])
            params = read(path)["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
            self.assertEqual(params["specularInput"]["scale"], .56)
            self.assertEqual(params["nprDiffuse"]["lighting"]["ambientColor"], self.profile["ambientColor"])
        with self.assertRaises(FileExistsError):
            install(self.project)

    def test_rejects_unsafe_input_before_install(self):
        for bad in ([.5, .5], [0, 1, float("nan")], [-1, 1, 1]):
            with self.assertRaises(ValueError):
                variant(self.project, dict(self.profile, ambientColor=bad))
        with self.assertRaises(ValueError):
            variant(self.project, dict(self.profile, materials=["../other.azurematerial"]))
        for changes in ({"direction": [0, 0, 0]}, {"id": "fill"}):
            with self.assertRaises(ValueError):
                variant(self.project, dict(self.profile, rearFill=dict(self.profile["rearFill"], **changes)))
        scene = copy.deepcopy(self.scene)
        scene["lights"][0]["shape"]["receivers"]["surfaces"] = True
        self.write(self.source, scene)
        with self.assertRaises(ValueError):
            install(self.project)
        self.assertFalse((self.project / "neutral").exists())
