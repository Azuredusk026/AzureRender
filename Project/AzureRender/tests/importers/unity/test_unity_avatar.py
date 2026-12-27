"""Public Animator with a static leading resource and two pieces of one skinned rig."""
from pathlib import Path
import tempfile
import unittest
import zlib

import numpy as np

from player_evidence import movement, selection
from test_unity_import import read, values
from test_unity_rigs import RigFixture, part, write_unity
from unity_source import animation_document, load_document


def scalar(name, start, end):
    return {"attribute": name, "classID": 95, "path": "", "curve": {"m_Curve": [
        {"time": 0, "value": start, "inSlope": 0, "outSlope": 0},
        {"time": 2, "value": end, "inSlope": 0, "outSlope": 0}]}}


class AvatarFixture(RigFixture):
    def __init__(self, root):
        super().__init__(root)
        guid = "37d8e73a922642afbd3c0570b50486a1"
        animator = next(data for _, _, kind, data in self.scene if kind == "Animator")
        animator["m_Avatar"] = {"fileID": 9000000, "guid": guid}
        self.scene = [*part(10, "View", 0, 20, "Camera", {"field of view": 50}),
                      *part(20, "Stand", 0, 33, "MeshFilter", {"m_Mesh": self.mesh["m_Mesh"]}),
                      (23, 23, "MeshRenderer", {"m_GameObject": {"fileID": 20}, "m_Materials": [{"fileID": 0}]}),
                      *self.scene]
        self.scene[1][3]["m_LocalPosition"]["z"] = -5
        self.scene[4][3]["m_LocalPosition"]["y"] = -1
        self.scene[4][3]["m_LocalPosition"]["z"] = 3
        self.bones = [{"m_HumanName": "Chest", "m_BoneName": "Left"},
                      {"m_HumanName": "Right Index Proximal", "m_BoneName": "Right"}]
        self.axis = {"m_PreQ": {"w": 1}, "m_PostQ": {"w": 1}, "m_Sgn": {"x": 1, "y": 1, "z": -1},
                     "m_Limit": {"m_Min": {"z": -0.5}, "m_Max": {"z": 1.2}}}
        self.avatar = {"m_HumanDescription": {"m_Human": self.bones},
                       "m_TOS": {"1": "Left", "2": "Right"},
                       "m_Avatar": {"m_Human": {"data": {"m_Skeleton": {"data": {
                           "m_Node": [{"m_AxesId": 0}, {"m_AxesId": 0}],
                           "m_ID": "0100000002000000", "m_AxesArray": [self.axis]}}}}}}
        (self.assets / "Rig.asset.meta").write_text("guid: " + guid + "\n")
        self.hold["m_FloatCurves"] += [scalar("Chest Front-Back", 0, 1),
                                       scalar("RightHand.Index.1 Stretched", 0, -1)]

    def compile(self, strict=True, name="out", *, clip_workers=1):
        write_unity(self.assets / "Rig.asset", (90, 9000000, "Avatar", self.avatar))
        return super().compile(strict, name, clip_workers=clip_workers)


class AvatarTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.fixture = AvatarFixture(Path(directory.name))

    def test_native_channels_skin_palette_and_controller_are_shared(self):
        assets, report = self.fixture.compile()
        scene = read(assets / "scene.azurelevel")
        self.assertEqual(report["diagnostics"], [])
        self.assertEqual(len(scene["resources"]), 2)
        self.assertEqual(report["bindings"][0]["clips"], 0)
        animated = [n for n in scene["nodes"] if "azure.animator" in n["components"]]
        self.assertEqual(len(animated), 1)
        graph = read(assets / animated[0]["components"]["azure.animator"]["data"]["asset"].split("/")[-1])
        self.assertEqual([s["clip"] for s in graph["states"]], [0, 1])
        self.assertEqual(len(report["bindings"]), 3)
        self.assertEqual(report["bindings"][1]["mesh"], report["bindings"][2]["mesh"])
        model = read(assets / report["bindings"][1]["mesh"])
        request = selection(report, report["humanoid"][0], model)
        self.assertEqual(request["id"], animated[0]["id"])
        self.assertEqual(len(request["joints"]), 2)
        self.assertGreater(len(request["vertices"]), 0)
        nodes = {n["name"]: i for i, n in enumerate(model["nodes"])}
        self.assertEqual(model["skins"][0]["joints"], [nodes["Left"], nodes["Right"]])
        for i, name in enumerate(("Left", "Right")):
            node = model["nodes"][nodes[name]]
            self.assertEqual(node["skin"], 0)
            primitive = model["meshes"][node["mesh"]]["primitives"][0]
            np.testing.assert_equal(values(model, primitive["attributes"]["JOINTS_0"])[:, 0], i)
        animation = model["animations"][0]
        targets = {(c["target"]["node"], c["target"]["path"]): animation["samplers"][c["sampler"]]
                   for c in animation["channels"]}
        for name, angle in (("Left", -1.2), ("Right", 0.5)):
            self.assertIn((nodes[name], "weights"), targets)
            channel = targets[nodes[name], "rotation"]
            q = values(model, channel["output"])
            np.testing.assert_allclose(q[0], [0, 0, 0, 1], atol=1e-6)
            np.testing.assert_allclose(q[-1], [0, 0, np.sin(angle/2), np.cos(angle/2)], atol=1e-6)
        for layer in graph["graphLayers"]:
            self.assertEqual({c["node"] for c in layer["morphChannels"] if c["clip"] == 0},
                             {nodes["Left"], nodes["Right"]})
        self.assertEqual(report["humanoid"][0]["mappedMuscles"], 2)

    def test_explicit_avatar_requires_unambiguous_bones(self):
        self.fixture.bones[0]["m_BoneName"] = "Missing"
        with self.assertRaisesRegex(ValueError, "Missing"):
            self.fixture.compile()
        self.assertFalse((self.fixture.root / "out").exists())

    def test_generic_avatar_keeps_transform_rig_ownership(self):
        self.fixture.avatar = {"m_Avatar": {"m_Human": {"data": {"m_HumanBoneIndex": [-1]*25}}}}
        self.fixture.hold["m_FloatCurves"] = self.fixture.hold["m_FloatCurves"][:2]
        assets, report = self.fixture.compile()
        self.assertEqual(report["humanoid"], [])
        self.assertEqual(len(report["controllers"]), 2)
        self.assertTrue((assets/"mesh-71.gltf").is_file())
        self.assertTrue((assets/"mesh-81.gltf").is_file())

    def test_packed_avatar_binds_body_and_fingers_without_display_labels(self):
        fixture = self.fixture
        fixture.bones.clear()
        human = fixture.avatar["m_Avatar"]["m_Human"]["data"]
        body = np.full(25, -1, dtype="<i4")
        body[8] = 0
        fingers = np.full(15, -1, dtype="<i4")
        fingers[3] = 1
        human["m_HumanBoneIndex"] = body.tobytes().hex()
        human["m_RightHand"] = {"data": {"m_HandBoneIndex": fingers.tobytes().hex()}}
        _, report = fixture.compile()
        self.assertEqual(report["humanoid"][0]["bones"], {"Chest": 2, "RightIndexProximal": 3})
        body[8] = 42
        human["m_HumanBoneIndex"] = body.tobytes().hex()
        with self.assertRaisesRegex(ValueError, "skeleton index"):
            fixture.compile(name="unresolved")

    def test_retarget_respects_asymmetric_avatar_limits_and_source_speed(self):
        self.fixture.axis["m_Limit"]["m_Max"]["z"] = .4
        control = self.fixture.assets / "Indicator.controller"
        control.write_text(control.read_text().replace("m_Name: hold\n  m_Speed: 1", "m_Name: hold\n  m_Speed: 2"))
        assets, report = self.fixture.compile()
        model = read(assets / report["bindings"][1]["mesh"])
        a = model["animations"][0]
        s = next(a["samplers"][c["sampler"]] for c in a["channels"]
                 if c["target"]["path"] == "rotation" and model["nodes"][c["target"]["node"]]["name"] == "Left")
        self.assertEqual(values(model, s["input"])[-1, 0], 1)
        self.assertAlmostEqual(values(model, s["output"])[-1, 2], np.sin(-.2), places=6)

    def test_unknown_muscle_does_not_count_as_bound(self):
        self.fixture.hold["m_FloatCurves"].append(scalar("Unrecognized DOF", 0, 1))
        with self.assertRaisesRegex(ValueError, "Unrecognized DOF"):
            self.fixture.compile()
        _, report = self.fixture.compile(strict=False)
        self.assertIn("unmapped-humanoid-muscle", {w["reason"] for w in report["diagnostics"]})
        self.assertEqual(report["humanoid"][0]["unmapped"], 1)

    def test_root_uses_target_human_scale_and_hip_parent_space(self):
        fixture = self.fixture
        fixture.bones.append({"m_HumanName": "Hips", "m_BoneName": "Hinge",
                              "m_Limit": {"m_Modified": 1, "m_Min": {}, "m_Max": {}}})
        human = fixture.avatar["m_Avatar"]["m_Human"]["data"]
        human.update(m_Scale=2.5, m_HumanBoneMass=[1])
        fixture.hold["m_FloatCurves"] += [scalar("RootT.y", 1, .5), scalar("RootT.z", -1, .75),
                                          scalar("RootQ.w", 1, 1), scalar("LeftHandT.x", 0, .5)]
        assets, report = fixture.compile()
        rig = report["humanoid"][0]
        self.assertEqual((rig["rootTracks"], rig["effectorTracks"]), (3, 1))
        model = read(assets / report["bindings"][1]["mesh"])
        clip = model["animations"][0]
        sampler = next(clip["samplers"][c["sampler"]] for c in clip["channels"]
                       if c["target"] == {"node": rig["bones"]["Hips"], "path": "translation"})
        np.testing.assert_allclose(values(model, sampler["output"])[[0, -1]],
                                   [[0, 2.5, 2.5], [0, 1.25, -1.875]], atol=1e-6)
        goal = rig["goalNodes"]["LeftHand"]
        self.assertEqual(model["nodes"][goal]["extras"]["humanoidGoal"], "LeftHand")
        target = next(clip["samplers"][c["sampler"]] for c in clip["channels"]
                      if c["target"] == {"node": goal, "path": "translation"})
        np.testing.assert_allclose(values(model, target["output"])[-1], [1.25, 1.25, -1.875], atol=1e-6)

    def test_renderer_visibility_is_independent_of_child_bones(self):
        fixture = self.fixture
        fixture.scene.extend(part(90, "Child", 71))
        source = next(data for _, key, _, data in fixture.scene if key == 72)
        source["m_Enabled"] = 0
        track = scalar("m_Enabled", 3.8301328e-06, 1)
        track.update(classID=25, path=f"path_0x{zlib.crc32(b'Left'):08X}_recovered")
        fixture.hold["m_FloatCurves"].append(track)
        assets, report = fixture.compile()
        node = report["bindings"][1]["meshNode"]
        model = read(assets / report["bindings"][1]["mesh"])
        surface = model["nodes"][node]
        bone = model["nodes"][report["humanoid"][0]["bones"]["Chest"]]
        self.assertEqual(surface["extensions"]["AZURE_node_opacity"]["opacity"], 0)
        self.assertIn(node, bone["children"])
        self.assertNotIn("extensions", bone)
        clip = model["animations"][0]
        key = clip["extensions"]["AZURE_node_opacity"]["channels"][0]
        self.assertEqual(key["node"], node)
        sampler = clip["samplers"][key["sampler"]]
        self.assertEqual(sampler["interpolation"], "STEP")
        np.testing.assert_equal(values(model, sampler["output"]).ravel(), [0, 1])
        self.assertIn({"node": node, "path": "weights"}, [c["target"] for c in clip["channels"]])

    def test_model_controller_and_level_have_stable_pre_registered_ids(self):
        first, _ = self.fixture.compile(name="first")
        second, _ = self.fixture.compile(name="second")
        ids = set()
        for item in first.iterdir():
            if item.suffix == ".azmeta":
                continue
            meta = item.with_suffix(item.suffix + ".azmeta")
            self.assertEqual(meta.read_bytes(), (second/meta.name).read_bytes())
            identity = read(meta)["id"]
            self.assertNotIn(identity, ids)
            ids.add(identity)
        self.assertGreaterEqual(len(ids), 4)

    def test_parallel_clip_order_goals_and_diagnostics_are_byte_identical(self):
        self.fixture.hold["m_FloatCurves"] += [scalar("LeftFootT.x", 0, .5), scalar("Unknown DOF", 0, .25)]
        self.fixture.lift["m_FloatCurves"] += [scalar("RightHandT.y", .1, .3), scalar("LeftFootT.z", -.5, 0)]
        first, serial = self.fixture.compile(False, "serial")
        second, parallel = self.fixture.compile(False, "parallel", clip_workers=2)
        self.assertEqual(serial["humanoid"][0]["unmapped"], 1)
        self.assertEqual(len(serial["humanoid"][0]["goalNodes"]), 2)
        self.assertEqual(serial["diagnostics"], parallel["diagnostics"])
        self.assertEqual(serial["outputs"], parallel["outputs"])
        self.assertEqual((first.parent/"unity-import.json").read_bytes(),
                         (second.parent/"unity-import.json").read_bytes())

    def test_avatar_step_holds_until_last_float32_before_key(self):
        source = self.fixture.hold["m_FloatCurves"][2]["curve"]["m_Curve"]
        source[0]["outSlope"] = "Infinity"
        source[1]["time"] = 1.125
        assets, report = self.fixture.compile()
        clip_node = report["humanoid"][0]["bones"]["Chest"]
        model = read(assets / report["bindings"][1]["mesh"])
        clip = model["animations"][0]
        sampler = next(clip["samplers"][c["sampler"]] for c in clip["channels"]
                       if c["target"] == {"node": clip_node, "path": "rotation"})
        times = values(model, sampler["input"]).ravel()
        i = np.where(times == 1.125)[0][0]
        self.assertEqual(times[i-1], np.nextafter(np.float32(1.125), np.float32(0)))
        q = values(model, sampler["output"])
        np.testing.assert_allclose(q[i-1], [0, 0, 0, 1], atol=1e-6)
        self.assertAlmostEqual(q[i, 2], np.sin(-.6), places=6)


class PoseEvidenceTests(unittest.TestCase):
    def test_rotation_sign_and_translation_alone_do_not_pass(self):
        def sample(q, position, model):
            return {"joints": [{"index": 4, "localRotation": q}],
                    "vertices": [{"world": position}], "model": model}

        rest = sample([0, 0, 0, 1], [0, 1, 0], [1, 0])
        moved = sample([0, 0, 0, -1], [1, 0, 0], [1, 0])
        with self.assertRaisesRegex(ValueError, "local joint rotation"):
            movement([rest, moved], {"Chest": 4})
        turn = sample([0, 0, .6, .8], [1, 0, 0], [1, .5])
        with self.assertRaisesRegex(ValueError, "stationary actor"):
            movement([rest, turn], {"Chest": 4})
        turn["model"] = rest["model"]
        metrics = movement([rest, moved, turn], {"Chest": 4})
        self.assertEqual(metrics["comparisonFrame"], 2)
        self.assertAlmostEqual(metrics["pairDegrees"], 2*np.degrees(np.arccos(.8)))


class CurveReaderTests(unittest.TestCase):
    def test_scalar_block_and_yaml_fallback_produce_identical_objects(self):
        text = """AnimationClip:
  m_FloatCurves:
  - curve:
      m_Curve:
      - serializedVersion: 3
        time: 1e-2
        value: -0.01
        inSlope: Infinity
        outSlope: -Infinity
        tangentMode: 1
        weightedMode: 0
        inWeight: 0
        outWeight: 0
      m_PreInfinity: 2
    attribute: Chest Front-Back
    classID: 95
  m_PPtrCurves: []
"""
        for data in (text, text.replace("1e-2", "'1e-2'"), text.replace("        inWeight: 0\n", ""),
                     text.replace("m_PreInfinity: 2", "m_PostInfinity: 2")):
            self.assertEqual(animation_document(data), load_document(data))
