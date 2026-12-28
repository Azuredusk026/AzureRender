"""Source-driven particle schedules, vertex streams and atomic publication."""

from base64 import b64decode
from copy import deepcopy
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


def constant(value):
    return {"minMaxState": "0", "scalar": str(value)}


class ParticleImport(unittest.TestCase):
    def setUp(self):
        self.mat = {"name": "dust", "shaderName": "Example/Unlit", "properties": {
            "m_Colors": [{"_BaseColor": dict.fromkeys("rgba", "1")}],
            "m_TexEnvs": [{"_MainTex": {"m_Texture": {"guid": "glow"}}}]}}
        initial = {"startLifetime": constant(2), "startSize": constant(.16), "startSpeed": constant(3),
                   "startRotation": constant(0), "startRotationX": constant(0), "gravityModifier": constant(0),
                   "startColor": {"minMaxState": "0", "maxColor": dict.fromkeys("rgba", "1")},
                   "maxNumParticles": "60"}
        self.modules = {"InitialModule": initial, "EmissionModule": {"enabled": "1", "rateOverTime": constant(3)}}
        self.draw = {"mode": "0", "enabled": True, "emitter": "12", "transform": "34", "materials": ["m"],
                     "particle": {"lengthInSec": "2", "startDelay": constant(0), "prewarm": "1",
                                  "simulationSpeed": "1", "modules": self.modules}}
        self.windows = {"Air": {"renderers": [self.draw]}}
        self.rule = {"duration": 3, "materials": {"dust": {"shader": "Example/Unlit", "texture": "_MainTex"}}}
        self.level = {"nodes": [{"id": "node-34", "components": {"azure.transform": {}}}], "resources": [],
                      "lightingVariants": {"skyViews": {"entries": [
                          {"name": "Air", "sky": {"particleKind": 2}, "activeNodes": []}]}}}

    def resolve(self, ref):
        self.assertEqual(ref["guid"], "glow")
        return Path("image.png")

    def read(self, path):
        return b"\x89PNG\r\n\x1a\n"

    def plan(self):
        from unity_window_particles import plan_particles
        return plan_particles(self, self.windows, {"m": self.mat}, {"Air": {"duration": 3}}, {"Air": self.rule})

    def test_per_axis_size_and_signed_roll_are_preserved(self):
        import math
        initial = self.modules["InitialModule"]
        initial.update(size3D="1", startSizeY=constant(1.6), startSizeZ=constant(.08),
                       startRotation=constant(-.25))
        plan = self.plan()
        gltf = json.loads(next(iter(plan["files"].values())))
        props = plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertEqual(props["randomRoll"], 0)
        self.assertEqual(props["sizeMin"], .16)
        for node in gltf["nodes"]:
            self.assertEqual(node["scale"], [1, 10, .5])
            self.assertAlmostEqual(node["rotation"][2], math.sin(.125))
        initial["startRotation"].update(minMaxState="3", minScalar=".75")
        plan = self.plan()
        gltf = json.loads(next(iter(plan["files"].values())))
        self.assertAlmostEqual(gltf["nodes"][0]["rotation"][2], math.sin(-.125))
        self.assertEqual(plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]["randomRoll"], .5)
        initial["startSizeY"].update(minMaxState="3", minScalar=".75")
        varied = self.plan()
        self.assertEqual(varied, self.plan())
        samples = [r["scale"] for r in json.loads(next(iter(varied["files"].values())))["nodes"]]
        self.assertEqual(len({s[1] for s in samples}), 6)
        self.assertTrue(all(s[0] == .16 and .75 <= s[1] <= 1.6 and s[2] == .08 for s in samples))
        self.assertEqual(varied["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]["sizeMin"], 1)

    def test_view_axis_rotation_is_independent_of_mesh_rotation(self):
        import math
        from unity_particle_model import _bind_transform
        initial = self.modules["InitialModule"]
        initial["startRotation"] = constant(math.radians(13))
        self.modules["RotationModule"] = dict(enabled="1", curve=dict(scalar="2", maxCurve={"m_Curve": []}))
        for mode in ("0", "3"):
            self.draw["mode"] = mode
            plan = self.plan()
            mesh = json.loads(next(iter(plan["files"].values())))
            z, w = mesh["nodes"][0]["rotation"][2:]
            self.assertAlmostEqual(2 * math.atan2(z, w), -math.radians(13))
            self.assertEqual(plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]["spin"], -2)
        self.assertAlmostEqual(_bind_transform(initial, billboard=False)["rotation"][2],
                               math.sin(math.radians(6.5)))

    def test_two_turn_uniform_roll_and_partial_range_guards(self):
        import math
        rotation = self.modules["InitialModule"]["startRotation"]
        rotation.update(minMaxState="3", minScalar="6.283185", scalar="-6.283185")
        plan = self.plan()
        props = plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertAlmostEqual(props["randomRoll"], math.pi)
        self.assertNotIn("rotation", json.loads(next(iter(plan["files"].values())))["nodes"][0])
        rotation.update(minScalar="5", scalar="5.5")
        plan = self.plan()
        q = json.loads(next(iter(plan["files"].values())))["nodes"][0]["rotation"]
        self.assertAlmostEqual(q[2], math.sin(-5.25 / 2))
        rotation.update(scalar="-5")
        with self.assertRaisesRegex(ValueError, "multi-turn"):
            self.plan()
        rotation.update(scalar="nan")
        with self.assertRaises(ValueError):
            self.plan()

    def test_builtin_plane_and_untextured_colored_mesh(self):
        import math
        from io import BytesIO
        from PIL import Image
        self.draw.update(mode="4", mesh={"fileID": "10210", "guid": "0000000000000000e000000000000000"})
        self.modules["InitialModule"].update(rotation3D="1", startRotationY=constant(math.pi / 2))
        props = self.mat["properties"]
        props["m_TexEnvs"] = [{"_MainTex": {"m_Texture": {
            "fileID": "10300", "guid": "0000000000000000f000000000000000"}}}]
        expected = self.plan()
        mesh = json.loads(next(iter(expected["files"].values())))
        self.assertEqual(mesh["accessors"][0]["count"], 4)
        self.assertAlmostEqual(mesh["nodes"][0]["rotation"][1], -math.sqrt(.5))
        pixel = Image.open(BytesIO(b64decode(mesh["images"][0]["uri"].split(",")[1])))
        self.assertEqual(pixel.getpixel((0, 0)), (255, 255, 255, 255))
        props["m_TexEnvs"] = [{"_Other": {"m_Texture": {"fileID": "0"}}}]
        self.assertEqual(expected, self.plan())
        props["m_TexEnvs"][0]["_Other"]["m_Texture"]["fileID"] = "123"
        with self.assertRaisesRegex(ValueError, "_MainTex"):
            self.plan()
        self.draw["mesh"]["fileID"] = "42"
        with self.assertRaisesRegex(ValueError, "built-in"):
            self.plan()

    def test_variable_leaf_burst_overlap_and_capacity(self):
        source = self.draw["particle"]
        source.update(looping="1", lengthInSec="2")
        self.modules["InitialModule"]["startLifetime"] = constant(5)
        burst = dict(time=.1, countCurve=constant(1), cycleCount=4, repeatInterval=.25)
        self.modules["EmissionModule"].update(rateOverTime=constant(0), m_Bursts=[burst])
        plan = self.plan()
        self.assertEqual(plan["slots"], 12)
        fields = [n["node"]["components"]["azure.particle-emitter"]["data"] for n in plan["plans"]]
        self.assertEqual([n["delay"] for n in fields], [.1, 2.1, 4.1])
        self.assertTrue(all(n["period"] == 6 and n["cycles"] == 4 and n["interval"] == .25 for n in fields))
        burst["countCurve"].update(minMaxState="3", minScalar="0")
        variable = self.plan()
        self.assertEqual(variable, self.plan())
        self.assertTrue(0 < variable["slots"] < 12)
        self.modules["InitialModule"]["maxNumParticles"] = "2"
        self.assertEqual(self.plan()["slots"], 2)
        burst["probability"] = "0"
        silent = self.plan()["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertFalse(silent["enabled"])
        burst["probability"] = "2"
        with self.assertRaises(ValueError):
            self.plan()

    def test_volume_and_integrated_axis_curves(self):
        self.modules["ShapeModule"] = dict(enabled="1", type="5", m_Scale=dict(x=3, y=4, z=5),
            m_Position=dict(x=1, y=2, z=3), m_Rotation=dict(x=0, y=0, z=0))
        def curve(start, end, slope):
            return dict(minMaxState="1", scalar=1, maxCurve={"m_Curve": [
                dict(time=0, value=start, outSlope=slope), dict(time=1, value=end, inSlope=slope)]})
        velocity = dict(enabled="1", x=curve(0, 2, 2), y=constant(1), z=curve(1, 0, "Infinity"),
                        orbitalY=constant(0))
        self.modules["VelocityModule"] = velocity
        plan = self.plan()
        props = plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertEqual(props["origin"], [1, 2, -3])
        self.assertEqual(props["extent"], [3, 4, 5])
        self.assertEqual(props["displacementClip"], 1)
        self.assertNotIn("velocity", props)
        mesh = json.loads(next(iter(plan["files"].values())))
        sampler = mesh["animations"][1]["samplers"][0]
        a = mesh["accessors"][sampler["output"]]
        raw = b64decode(mesh["buffers"][0]["uri"].split(",")[1])
        offset = mesh["bufferViews"][a["bufferView"]]["byteOffset"] + a.get("byteOffset", 0)
        self.assertEqual(struct.unpack_from("<3f", raw, offset + 12 * (a["count"]//2)), (.5, 1, -1))
        self.assertEqual(struct.unpack_from("<3f", raw, offset + 12 * (a["count"]-1)), (2, 2, -2))
        velocity["x"]["maxCurve"]["m_Curve"][1]["time"] = 0
        with self.assertRaisesRegex(ValueError, "increasing"):
            self.plan()

    def test_atlas_uses_adjacent_roots_and_preserves_a_stable_row(self):
        uv = dict(enabled="1", tilesX="2", tilesY="2", animationType="1", cycles="1",
                  rowMode="1", startFrame=constant(0), frameOverTime=dict(minMaxState="3", minScalar=0, scalar=.9999))
        self.modules["UVModule"] = uv
        plan = self.plan()
        props = plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertEqual((props["atlasFrames"], props["atlasCycles"], plan["slots"]), (2, 1, 12))
        mesh = json.loads(next(iter(plan["files"].values())))
        raw = b64decode(mesh["buffers"][0]["uri"].split(",")[1])
        def origin(i):
            attrs = mesh["meshes"][mesh["nodes"][i]["mesh"]]["primitives"][0]["attributes"]
            a = mesh["accessors"][attrs["TEXCOORD_0"]]
            v = mesh["bufferViews"][a["bufferView"]]
            return struct.unpack_from("<2f", raw, v["byteOffset"] + a.get("byteOffset", 0))
        for i in range(0, 12, 2):
            a, b = origin(i), origin(i+1)
            self.assertEqual(a[1], b[1])
            self.assertEqual({a[0], b[0]}, {0, .5})
        self.assertEqual(plan, self.plan())
        uv.update(animationType="0", cycles=2)
        self.assertEqual(self.plan()["slots"], 24)
        uv.update(tilesX="64", tilesY="64")
        with self.assertRaisesRegex(ValueError, "atlas"):
            self.plan()
        uv.update(tilesX="2", tilesY="2", timeMode="1")
        with self.assertRaisesRegex(ValueError, "lifetime"):
            self.plan()

    def test_continuous_birth_and_vertical_billboard(self):
        from unity_window_particles import install_particles
        child = deepcopy(self.draw)
        child.update(emitter="13", transform="35", mode="3")
        self.windows["Air"]["renderers"].insert(0, child)
        row = {"type": "0", "properties": "2", "emitProbability": "1", "emitter": {"fileID": "13"}}
        self.modules["SubModule"] = {"enabled": "1", "subEmitters": [row]}
        self.level["nodes"].append({"id": "node-35", "parentId": "node-34",
                                    "components": {"azure.transform": {"data": {}}}})
        plan = self.plan()
        self.assertEqual(plan["slots"], 6 + 6*6)
        props = plan["plans"][1]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertEqual(props["birthSource"], plan["plans"][0]["node"]["id"])
        self.assertEqual(props["sourceSlots"], 6)
        self.assertTrue(props["inheritSize"] and props["upright"] and props["billboard"])
        self.assertFalse(props["prewarm"])
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            transform = self.level["nodes"][-1]["components"]["azure.transform"]["data"]
            transform["translation"] = [1, 0, 0]
            with self.assertRaisesRegex(ValueError, "shared transform"):
                install_particles(folder, self.level, {"scenery": {}}, plan)
            self.assertEqual(list(folder.iterdir()), [])
            transform.clear()
            self.assertEqual(install_particles(folder, self.level, {"scenery": {}}, plan)["pools"], 2)
        row["properties"] = "4"
        with self.assertRaisesRegex(ValueError, "inheritance"):
            self.plan()
        row.update(properties="2", emitProbability=".5")
        with self.assertRaisesRegex(ValueError, "deterministic"):
            self.plan()

    def test_pool_clock_and_atomic_installation(self):
        from unity_window_particles import install_particles
        self.rule["clock"] = True
        expected = self.plan()
        self.assertEqual(expected["slots"], 6)
        self.assertEqual(expected["files"], self.plan()["files"])
        view = {"scenery": {}}
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            conflict = folder / list(expected["files"])[-1]
            conflict.write_bytes(b"owner")
            before = deepcopy(self.level)
            with self.assertRaisesRegex(ValueError, "occupied"):
                install_particles(folder, self.level, view, expected)
            self.assertEqual(self.level, before)
            self.assertEqual(list(folder.iterdir()), [conflict])
            self.assertEqual(conflict.read_bytes(), b"owner")
            conflict.unlink()
            report = install_particles(folder, self.level, view, expected)
            self.assertEqual(report["clocks"], 1)
            draw = self.level["nodes"][-1]
            self.assertEqual(view["scenery"]["particleClocks"]["Air"]["node"], draw["id"])
            self.assertEqual(draw["components"]["azure.particle-emitter"]["data"]["clockNode"], draw["id"])
            entry = self.level["lightingVariants"]["skyViews"]["entries"][0]
            self.assertEqual(entry["sky"]["particleKind"], 0)
            self.assertEqual(entry["activeNodes"], [draw["id"]])

    def test_vertex_streams_are_written_as_real_accessors(self):
        custom = {"enabled": "1", "mode0": "1", "mode1": "1", "vectorComponentCount0": "4",
                  "vectorComponentCount1": "2"}
        for index, values in enumerate(((.25, .5, .75, .125), (-2., 4.))):
            for i, value in enumerate(values):
                custom[f"vector{index}_{i}"] = constant(value)
        self.modules["CustomDataModule"] = custom
        gltf = json.loads(next(iter(self.plan()["files"].values())))
        blob = b64decode(gltf["buffers"][0]["uri"].split(",")[1])
        attrs = gltf["meshes"][0]["primitives"][0]["attributes"]
        for name, values in (("COLOR_0", (.25,.5,.75,.125)), ("TEXCOORD_1", (-2.,4.))):
            accessor = gltf["accessors"][attrs[name]]
            offset = gltf["bufferViews"][accessor["bufferView"]]["byteOffset"]
            self.assertEqual(struct.unpack_from("<"+"f"*len(values), blob, offset), values)
        custom["mode0"] = custom["mode1"] = "0"
        gltf = json.loads(next(iter(self.plan()["files"].values())))
        self.assertNotIn("TEXCOORD_1", gltf["meshes"][0]["primitives"][0]["attributes"])

    def test_world_gravity_and_explicit_local_overrides(self):
        def data():
            return self.plan()["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertNotIn("worldAcceleration", data())
        self.modules["InitialModule"]["gravityModifier"] = constant(2)
        self.assertTrue(data()["worldAcceleration"])
        self.assertEqual(data()["acceleration"], [0, -19.62, 0])
        self.rule["gravity"] = [0, 0, 4]
        self.assertNotIn("worldAcceleration", data())
        self.assertEqual(data()["acceleration"], [0, 0, 8])
        self.rule["gravitySpace"] = "world"
        self.assertTrue(data()["worldAcceleration"])
        self.rule["gravitySpace"] = "camera"
        with self.assertRaisesRegex(ValueError, "gravitySpace"):
            self.plan()

    def test_nonuniform_curve_and_end_of_life_children(self):
        curve = {"minMaxState": "1", "scalar": "4", "maxCurve": {"m_Curve": [
            {"time": 0, "value": 0, "outSlope": 1}, {"time": 1, "value": 1, "inSlope": 1}]}}
        emission = self.modules["EmissionModule"]
        emission["rateOverTime"] = curve
        plans = self.plan()["plans"]
        self.assertEqual(len(plans), 4)
        fields = [v["node"]["components"]["azure.particle-emitter"]["data"] for v in plans]
        self.assertAlmostEqual(fields[0]["delay"], 1)
        self.assertAlmostEqual(fields[-1]["delay"], 2)
        emission.update(rateOverTime=constant(0), m_Bursts=[
            dict(time=0, countCurve=constant(2), cycleCount=1, repeatInterval=.1)])
        child = deepcopy(self.draw)
        child["emitter"] = "35"
        child["particle"]["modules"]["EmissionModule"]["m_Bursts"][0]["countCurve"] = constant(9)
        self.windows["Air"]["renderers"].append(child)
        sub = {"type": "2", "emitProbability": "1", "emitter": {"fileID": "35"}}
        self.modules["InitialModule"]["gravityModifier"] = constant(2)
        self.modules["SubModule"] = {"enabled": "1", "subEmitters": [sub]}
        plan = self.plan()
        self.assertEqual(plan["slots"], 20)
        data = plan["plans"][-1]["node"]["components"]["azure.particle-emitter"]["data"]
        self.assertEqual((data["delay"], data["flight"], data["count"], data["launches"]), (2, 2, 9, 2))
        self.assertEqual(data["launchAcceleration"], [0, -19.62, 0])
        self.assertEqual(data["acceleration"], [0, 0, 0])
        self.assertTrue(data["worldAcceleration"])
        self.assertTrue(plan["plans"][0]["node"]["components"]["azure.particle-emitter"]["data"]["worldAcceleration"])
        sub["emitter"]["fileID"] = "bad"
        with self.assertRaisesRegex(ValueError, "subemitter"):
            self.plan()

    def test_unknown_shader_missing_binding_and_budget_are_rejected(self):
        from unity_window_particles import install_particles
        self.rule["clock"] = True
        self.rule["duration"] = 4
        with self.assertRaisesRegex(ValueError, "clock"):
            self.plan()
        self.rule["duration"] = 3
        self.level["nodes"] = []
        with tempfile.TemporaryDirectory() as temp:
            with self.assertRaisesRegex(ValueError, "binding"):
                install_particles(Path(temp), self.level, {"scenery": {}}, self.plan())
            self.assertEqual(list(Path(temp).iterdir()), [])
        self.modules["InitialModule"]["maxNumParticles"] = "10000"
        self.modules["EmissionModule"]["rateOverTime"] = constant(3000)
        with self.assertRaisesRegex(ValueError, "palette"):
            self.plan()
        self.mat["shaderName"] = "other"
        with self.assertRaisesRegex(ValueError, "shader"):
            self.plan()


if __name__ == "__main__":
    unittest.main()
