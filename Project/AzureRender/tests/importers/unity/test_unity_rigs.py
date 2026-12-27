"""Public triangle meshes driven by one Animator. Inspect the exported graph and glTF."""
import os
from pathlib import Path
import shutil
import tempfile
import unittest

import numpy as np
import yaml

from test_unity_import import HERE, read, values
from compile import compile_project


def write_unity(path, *documents):
    text = "%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n"
    for tag, file_id, kind, data in documents:
        text += f"--- !u!{tag} &{file_id}\n" + yaml.safe_dump({kind: data}, sort_keys=False)
    path.write_text(text, encoding="utf-8")


def morph(path, end, value, name="Pulse", start=0):
    return {"path": path, "attribute": "blendShape." + name, "classID": 137,
            "curve": {"m_Curve": [{"time": start, "value": 0, "inSlope": 0, "outSlope": 0},
                                  {"time": end, "value": value, "inSlope": 0, "outSlope": 0}]}}


def part(key, name, parent, tag=None, component=None, data=None, x=0):
    refs = [{"component": {"fileID": key + 1}}]
    if component:
        refs.append({"component": {"fileID": key + 2}})
    transform = {"m_GameObject": {"fileID": key}, "m_Father": {"fileID": parent},
                 "m_LocalPosition": {"x": x, "y": 0, "z": 3 if x else 0},
                 "m_LocalRotation": {"x": 0, "y": 0, "z": 0, "w": 1},
                 "m_LocalScale": {"x": 1, "y": 1, "z": 1}}
    yield 1, key, "GameObject", {"m_Name": name, "m_Component": refs}
    yield 4, key + 1, "Transform", transform
    if component:
        yield tag, key + 2, component, {"m_GameObject": {"fileID": key}, **data}


def skinned(key, name, parent, mesh, x=0):
    # Each triangle uses its own transform as the joint with an identity bind pose.
    skin = dict(mesh, m_Bones=[{"fileID": key + 1}], m_RootBone={"fileID": key + 1})
    return part(key, name, parent, 137, "SkinnedMeshRenderer", skin, x)


class RigFixture:
    """Build a small shared-controller project in a caller-owned directory."""

    def __init__(self, root):
        self.root = Path(root)
        self.assets = self.root / "source/Assets"
        self.assets.mkdir(parents=True)
        public = HERE / "fixture/Assets"
        for name in ("Hinge.asset", "Hinge.mask", "Indicator.controller"):
            shutil.copyfile(public / name, self.assets / name)
        for name in ("Hinge.asset", "Hinge.mask", "Indicator.controller", "Hold.anim", "Lift.anim"):
            shutil.copyfile(public / (name + ".meta"), self.assets / (name + ".meta"))
        control = self.assets / "Indicator.controller"
        text = control.read_text(encoding="utf-8").replace("m_HasFixedDuration: 1", "m_HasFixedDuration: 0")
        control.write_text(text.replace("m_HasExitTime: 0", "m_HasExitTime: 1\n  m_ExitTime: 0.75\n"
                                        "  m_TransitionOffset: 0.25"), encoding="utf-8")
        self.animator = {"m_Controller": {"fileID": 9100000, "guid": "62a4ab1f4888544faaf9e84b993b26dd"}}
        self.mesh = {"m_Mesh": {"fileID": 4300000, "guid": "1e9ac9a8dbc45229a25ec2a4b820910f"},
                     "m_Materials": [{"fileID": 0}], "m_BlendShapeWeights": [15]}
        self.scene = [*part(50, "Rig", 0, 95, "Animator", self.animator), *part(60, "Hinge", 51),
                      *skinned(70, "Left", 51, self.mesh, -2),
                      *skinned(80, "Right", 51, self.mesh, 2)]
        self.hold = {"m_Name": "Hold", "m_FloatCurves": [morph("Left", .5, 25), morph("Right", 2, 80)],
                     "m_Events": [{"time": 1.75, "functionName": "pulse"}]}
        self.lift = {"m_Name": "Lift", "m_FloatCurves": [morph("Right", 3, 60)],
                     "m_AnimationClipSettings": {"m_LoopTime": 1},
                     "m_Events": [{"time": 2.5, "functionName": "settle"}]}

    def compile(self, strict=True, name="out", *, clip_workers=1):
        write_unity(self.assets / "Rig.unity", *self.scene)
        for data in (self.hold, self.lift):
            write_unity(self.assets / (data["m_Name"] + ".anim"), (74, 7400000, "AnimationClip", data))
        output = self.root / name
        report = compile_project(self.assets.parent, "Assets/Rig.unity", output, strict=strict,
                                 clip_workers=clip_workers)
        return output / "assets", report


class UnityRigTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="A1-A3-rigs-", dir=os.environ.get("TEMP"))
        self.addCleanup(tmp.cleanup)
        self.rig = RigFixture(tmp.name)

    def test_shared_clock_and_renderer_local_weights(self):
        output, report = self.rig.compile()
        self.assertEqual(report["diagnostics"], [])
        self.assertEqual([item["clips"] for item in report["bindings"]], [2, 2])
        for key, node, final in ((71, 2, .25), (81, 3, .8)):
            with self.subTest(renderer=key):
                model = read(output / f"mesh-{key}.gltf")
                self.assertEqual(model["skins"][0]["joints"], [node])
                self.assertEqual(model["nodes"][node]["translation"], [-2 if key == 71 else 2, 0, -3])
                graph = read(output / f"motion-{key}.json")
                self.assertEqual([s["clip"] for s in graph["states"]], [0, 1])
                self.assertEqual([s["loop"] for s in graph["states"]], [False, True])
                self.assertEqual([(t["clip"], t["duration"], t["events"][0]["seconds"])
                                  for t in graph["eventTracks"]], [(0, 2, 1.75), (1, 3, 2.5)])
                edge = graph["transitions"][0]
                self.assertEqual((edge["afterSeconds"], edge["blendSeconds"], edge["startSeconds"]),
                                 (1.5, .4, .75))
                indices = [0] if key == 71 else [0, 1]
                for layer in graph["graphLayers"]:
                    self.assertEqual(layer["morphChannels"],
                                     [{"clip": i, "node": node, "targets": [0]} for i in indices])
                for i, anim in enumerate(model["animations"]):
                    inputs = [values(model, sampler["input"]).ravel() for sampler in anim["samplers"]]
                    self.assertEqual((min(times[0] for times in inputs), max(times[-1] for times in inputs)),
                                     (0, (2, 3)[i]))
                    weights = [c for c in anim["channels"] if c["target"]["path"] == "weights"]
                    if i in indices:
                        self.assertEqual([c["target"]["node"] for c in weights], [node])
                        sampler = anim["samplers"][weights[0]["sampler"]]
                        self.assertEqual(sampler["interpolation"], "CUBICSPLINE")
                        actual = values(model, sampler["output"]).ravel()[-2]
                        np.testing.assert_allclose(actual, final if i == 0 else .6)
                    else:
                        self.assertFalse(weights)
                        self.assertEqual(len(anim["channels"]), 1)
                        channel = anim["channels"][0]
                        self.assertEqual(channel["target"], {"node": node, "path": "translation"})
                        sampler = anim["samplers"][channel["sampler"]]
                        np.testing.assert_equal(inputs[0], [0, 3])
                        np.testing.assert_equal(values(model, sampler["output"]), [[-2, 0, -3], [-2, 0, -3]])
                        np.testing.assert_allclose(model["nodes"][node]["weights"], [.15])

    def test_float32_time_buckets_keep_last_authored_key(self):
        curve = self.rig.hold["m_FloatCurves"][0]["curve"]["m_Curve"]
        curve[-1].update(time=.50000001, value=25)
        curve.append({"time": .50000002, "value": 75, "inSlope": 0, "outSlope": 0})
        output, _ = self.rig.compile()
        model = read(output / "mesh-71.gltf")
        animation = model["animations"][0]
        channel = next(item for item in animation["channels"] if item["target"]["path"] == "weights")
        sampler = animation["samplers"][channel["sampler"]]
        times = values(model, sampler["input"]).ravel()
        self.assertEqual(np.count_nonzero(times == np.float32(.5)), 1)
        rows = values(model, sampler["output"]).reshape(-1, 3, 1)
        index = int(np.flatnonzero(times == np.float32(.5))[0])
        np.testing.assert_allclose(rows[index, 1, 0], .75)

    def test_speed_can_collapse_distinct_native_times_across_components(self):
        control = self.rig.assets / "Indicator.controller"
        control.write_text(control.read_text().replace("m_Name: hold\n  m_Speed: 1", "m_Name: hold\n  m_Speed: 0.7"))
        for axis, time in zip("xz", (1.9166666, 1.9166667)):
            self.rig.hold["m_FloatCurves"].append({
                "path": "", "attribute": "RootT." + axis, "classID": 95,
                "curve": {"m_Curve": [{"time": 0, "value": 0, "inSlope": 0, "outSlope": 0},
                                      {"time": time, "value": 1, "inSlope": 0, "outSlope": 0}]}})
        output, _ = self.rig.compile()
        model = read(output / "mesh-71.gltf")
        sampler = model["animations"][0]["samplers"][0]
        times = values(model, sampler["input"]).ravel()
        self.assertTrue(np.all(np.diff(times) > 0), times)
        triples = values(model, sampler["output"]).reshape(len(times), 3, 3)
        np.testing.assert_allclose(triples[1, 1], [1, 0, -1])

    def test_humanoid_root_motion_and_muscle_tracks_are_retained(self):
        curve = {"m_Curve": [{"time": 0, "value": 0, "inSlope": 0, "outSlope": 0},
                              {"time": 1, "value": 0.25, "inSlope": 0, "outSlope": 0}]}
        self.rig.hold["m_FloatCurves"].extend([
            {"path": "", "attribute": "RootT.x", "classID": 95, "curve": curve},
            {"path": "", "attribute": "Chest Left-Right", "classID": 95, "curve": curve},
        ])
        output, report = self.rig.compile()
        self.assertFalse(report["diagnostics"])
        model = read(output / "mesh-71.gltf")
        animation = model["animations"][0]
        self.assertIn({"node": 0, "path": "translation"}, [row["target"] for row in animation["channels"]])
        tracks = animation["extras"]["azureHumanoid"]["tracks"]
        self.assertEqual([(row["attribute"], row["keyCount"]) for row in tracks], [("Chest Left-Right", 2)])

    def test_humanoid_track_summary_retimes_with_state_speed(self):
        curve = {"m_Curve": [{"time": 0, "value": 0, "inSlope": 0, "outSlope": 0},
                              {"time": 1, "value": 0.25, "inSlope": 0, "outSlope": 0}]}
        self.rig.hold["m_FloatCurves"].append(
            {"path": "", "attribute": "Chest Left-Right", "classID": 95, "curve": curve})
        control = self.rig.assets / "Indicator.controller"
        control.write_text(control.read_text(encoding="utf-8").replace(
            "m_Name: hold\n  m_Speed: 1", "m_Name: hold\n  m_Speed: 2"), encoding="utf-8")
        output, _ = self.rig.compile()
        animation = read(output / "mesh-71.gltf")["animations"][0]
        track = animation["extras"]["azureHumanoid"]["tracks"][0]
        self.assertEqual((track["start"], track["end"]), (0, .5))

    def test_only_authorized_renderer_paths_and_properties_can_extend_a_clip(self):
        self.rig.scene.extend(part(90, "Nested", 51, 95, "Animator", {"m_Controller": {"fileID": 0}}))
        self.rig.scene.extend(skinned(100, "Right", 91, self.rig.mesh))
        self.rig.hold["m_FloatCurves"].extend([
            morph("Missing", 9, 75), morph("Nested/Right", 9, 75), morph("Hinge", 9, 75),
            morph("Right", 9, 75, "Missing"), dict(morph("Left", 9, 75), classID=4),
            dict(morph("Right", 9, 75), attribute="m_Unknown"),
        ])
        with self.assertRaisesRegex(ValueError, "unbound-float-curve"):
            self.rig.compile()
        self.assertFalse((self.rig.root / "out").exists())
        output, report = self.rig.compile(strict=False, name="review")
        self.assertCountEqual([(row["field"], row["reason"]) for row in report["diagnostics"]],
                              [(field, "unbound-float-curve") for field in (
                                  "Missing.blendShape.Pulse", "Nested/Right.blendShape.Pulse",
                                  "Hinge.blendShape.Pulse", "Right.blendShape.Missing",
                                  "Left.blendShape.Pulse", "Right.m_Unknown")])
        for key in (71, 81):
            graph = read(output / f"motion-{key}.json")
            self.assertEqual(graph["eventTracks"][0]["duration"], 2)
        self.assertFalse((output / "motion-101.json").exists())

    def test_mesh_filter_shares_the_clock_but_cannot_own_a_skinned_property(self):
        plain = list(part(90, "Plain", 51, 33, "MeshFilter", {"m_Mesh": self.rig.mesh["m_Mesh"]}, 1))
        plain[0][3]["m_Component"].append({"component": {"fileID": 93}})
        self.rig.scene.extend(plain)
        self.rig.scene.append((23, 93, "MeshRenderer", {"m_GameObject": {"fileID": 90},
                                                        "m_Materials": [{"fileID": 0}]}))
        self.rig.hold["m_FloatCurves"].append(morph("Plain", 9, 75))
        with self.assertRaisesRegex(ValueError, "Plain.blendShape.Pulse"):
            self.rig.compile()
        self.rig.hold["m_FloatCurves"].pop()
        output, _ = self.rig.compile()
        model = read(output / "mesh-91.gltf")
        graph = read(output / "motion-91.json")
        self.assertTrue(all("morphChannels" not in layer for layer in graph["graphLayers"]))
        for anim, end in zip(model["animations"], (2, 3), strict=True):
            self.assertEqual(len(anim["channels"]), 1)
            self.assertEqual(anim["channels"][0]["target"], {"node": 4, "path": "translation"})
            np.testing.assert_equal(values(model, anim["samplers"][0]["input"]).ravel(), [0, end])

    def test_declared_end_and_late_keys_hold_outer_values_without_resampling(self):
        self.rig.hold["m_AnimationClipSettings"] = {"m_StartTime": 0, "m_StopTime": 4}
        self.rig.hold["m_Events"][0]["time"] = 3.5
        left, right = self.rig.hold["m_FloatCurves"]
        for curve in (left, right):
            first, last = curve["curve"]["m_Curve"]
            first.update(time=.125, value=10, inSlope=-90, outSlope=25)
            last.update(inSlope=35, outSlope=90)
        output, _ = self.rig.compile()
        for key, end, weight in ((71, .5, .25), (81, 2, .8)):
            model = read(output / f"mesh-{key}.gltf")
            graph = read(output / f"motion-{key}.json")
            self.assertEqual(graph["eventTracks"][0]["duration"], 4)
            self.assertEqual(graph["transitions"][0]["afterSeconds"], 3)
            anim = model["animations"][0]
            self.assertEqual(len(anim["samplers"]), 1)
            sampler = anim["samplers"][0]
            np.testing.assert_equal(values(model, sampler["input"]).ravel(), [0, .125, end, 4])
            np.testing.assert_allclose(values(model, sampler["output"]).reshape(-1, 3),
                                       [[0, .1, 0], [0, .1, .25], [.35, weight, 0], [0, weight, 0]])

    def test_reused_controller_resolves_indices_per_animator_and_mesh(self):
        # The second rig visits Right first. Its extra target shifts Pulse to slot 1.
        extra = self.rig.assets / "Extra.asset"
        mesh = (self.rig.assets / "Hinge.asset").read_text(encoding="utf-8")
        extra.write_text(mesh.replace("    channels:\n", "    channels:\n    - name: Slide\n"
                                      "      frameIndex: 0\n      frameCount: 1\n"), encoding="utf-8")
        (self.rig.assets / "Extra.asset.meta").write_text("guid: " + "a" * 32 + "\n", encoding="utf-8")
        right = dict(self.rig.mesh, m_Mesh={"fileID": 4300000, "guid": "a" * 32}, m_BlendShapeWeights=[40, 10])
        self.rig.scene.extend([*part(150, "RigB", 0, 95, "Animator", self.rig.animator),
                               *part(160, "Hinge", 151),
                               *skinned(180, "Right", 151, right, 3),
                               *skinned(170, "Left", 151, self.rig.mesh, -3)])
        output, report = self.rig.compile()
        self.assertEqual(len(report["controllers"]), 4)
        for key, node, slot, expected in ((71, 2, 0, [.25]), (81, 3, 0, [.8]),
                                          (181, 2, 1, [.4, .8]), (171, 3, 0, [.25])):
            graph = read(output / f"motion-{key}.json")
            self.assertEqual(graph["graphLayers"][0]["morphChannels"][0],
                             {"clip": 0, "node": node, "targets": [slot]})
            model = read(output / f"mesh-{key}.gltf")
            anim = model["animations"][0]
            self.assertEqual(anim["channels"][0]["target"], {"node": node, "path": "weights"})
            outputs = values(model, anim["samplers"][0]["output"]).reshape(-1, 3, len(expected))
            np.testing.assert_allclose(outputs[-1, 1], expected)

    def test_shared_transform_and_idle_layer_do_not_compete_for_translation(self):
        translation = dict(morph("Left", 1, 4, start=.25), attribute="m_LocalPosition.x", classID=4)
        self.rig.hold["m_FloatCurves"].append(translation)
        output, _ = self.rig.compile()
        for key in (71, 81):
            model = read(output / f"mesh-{key}.gltf")
            animated, idle = model["animations"]
            authored = {"node": 2, "path": "translation"}
            self.assertEqual(animated["channels"][0]["target"], authored)
            sampler = animated["samplers"][0]
            np.testing.assert_equal(values(model, sampler["input"]).ravel(), [0, .25, 1, 2])
            np.testing.assert_equal(values(model, sampler["output"])[1::3],
                                    [[0, 0, -3], [0, 0, -3], [4, 0, -3], [4, 0, -3]])
            if key == 71:
                self.assertNotIn(authored, [c["target"] for c in idle["channels"]])
                self.assertEqual(idle["channels"][0]["target"], {"node": 2, "path": "scale"})
                np.testing.assert_equal(values(model, idle["samplers"][0]["output"]), [[1, 1, 1], [1, 1, 1]])

    def test_fully_animated_nodes_leave_the_idle_clock_on_one_inert_leaf(self):
        self.rig.scene.extend(part(90, "AnimationClock", 71))
        for path in ("", "Left"):
            for attr, value in (("m_LocalPosition.x", 4), ("m_LocalScale.x", 1), ("m_LocalRotation.x", 0)):
                curve = dict(morph(path, 1, value), attribute=attr, classID=4)
                if attr == "m_LocalScale.x":
                    curve["curve"]["m_Curve"][0]["value"] = 1
                self.rig.hold["m_FloatCurves"].append(curve)
        output, _ = self.rig.compile()
        model = read(output / "mesh-71.gltf")
        _, idle = model["animations"]
        self.assertEqual(len(model["nodes"]), 6)
        self.assertEqual(model["nodes"][2]["children"], [3, 5])
        self.assertNotEqual(model["nodes"][3]["name"], model["nodes"][5]["name"])
        self.assertEqual([c["target"] for c in idle["channels"]], [{"node": 5, "path": "translation"}])
        np.testing.assert_equal(values(model, idle["samplers"][0]["output"]), np.zeros((2, 3)))
        self.assertEqual(len(read(output / "mesh-81.gltf")["nodes"]), 5)

    def test_root_renderer_and_child_share_a_single_layer_timeline(self):
        control = self.rig.assets / "Indicator.controller"
        text = control.read_text(encoding="utf-8")
        text = text[:text.index("  - m_Name: Needle")] + text[text.index("--- !u!1107"):]
        control.write_text(text[:text.index("  m_Conditions:")] + "  m_Conditions: []\n", encoding="utf-8")
        self.rig.scene = [*skinned(50, "Rig", 0, self.rig.mesh, 4), *part(60, "Hinge", 51),
                          *skinned(80, "Right", 51, self.rig.mesh, 2)]
        self.rig.scene[0][3]["m_Component"].append({"component": {"fileID": 53}})
        self.rig.scene.append((95, 53, "Animator", {"m_GameObject": {"fileID": 50}, **self.rig.animator}))
        self.rig.hold["m_FloatCurves"][0]["path"] = ""
        self.rig.lift["m_FloatCurves"] = [morph("", 3, 35)]
        output, _ = self.rig.compile()
        level = read(output / "scene.azurelevel")
        for key in (51, 81):
            rendered = next(node for node in level["nodes"] if node["id"] == f"mesh-{key}")
            component = rendered["components"]["azure.animator"]["data"]
            self.assertEqual(component["asset"], f"assets:/motion-{key}.json")
            graph = read(output / f"motion-{key}.json")
            self.assertEqual((graph["schemaVersion"], graph["initial"]), (6, component["state"]))
            self.assertEqual(graph["timeline"], [{"from": "hold", "to": "lift", "afterSeconds": 1.5,
                                                  "blendSeconds": .4, "startSeconds": .75}])
            self.assertEqual([t["events"][0]["name"] for t in graph["eventTracks"]], ["pulse", "settle"])
            lift = read(output / f"mesh-{key}.gltf")["animations"][1]
            target = {"node": 0, "path": "weights"} if key == 51 else {"node": 2, "path": "translation"}
            self.assertEqual([c["target"] for c in lift["channels"]], [target])

    def test_invalid_sibling_curve_and_out_of_range_event_abort_the_project(self):
        key = self.rig.lift["m_FloatCurves"][0]["curve"]["m_Curve"][-1]
        key["weightedMode"] = 1
        with self.assertRaisesRegex(ValueError, "Weighted Unity tangents"):
            self.rig.compile()
        self.assertFalse((self.rig.root / "out").exists())
        key["weightedMode"] = 0
        self.rig.lift["m_Events"][0]["time"] = 3.1
        with self.assertRaisesRegex(ValueError, "Invalid event.*Lift.anim"):
            self.rig.compile()
        self.assertFalse((self.rig.root / "out").exists())

    def test_same_leaf_name_uses_full_relative_path(self):
        self.rig.scene = [*part(50, "Rig", 0, 95, "Animator", self.rig.animator), *part(60, "Hinge", 51),
                          *part(90, "Left", 51), *part(100, "Right", 51),
                          *skinned(70, "Panel", 91, self.rig.mesh, -2),
                          *skinned(80, "Panel", 101, self.rig.mesh, 2)]
        for data in (self.rig.hold, self.rig.lift):
            for row in data["m_FloatCurves"]:
                row["path"] += "/Panel"
        output, _ = self.rig.compile()
        for key, node, weight in ((71, 3, .25), (81, 5, .8)):
            model = read(output / f"mesh-{key}.gltf")
            hold = model["animations"][0]
            self.assertEqual([c["target"] for c in hold["channels"]], [{"node": node, "path": "weights"}])
            np.testing.assert_allclose(values(model, hold["samplers"][0]["output"]).ravel()[-2], weight)
        self.rig.lift["m_FloatCurves"][0]["path"] = "Panel"
        with self.assertRaisesRegex(ValueError, r"Panel\.blendShape\.Pulse.*unbound-float-curve"):
            self.rig.compile(name="ambiguous")

    def test_unbound_only_clip_is_diagnosed_instead_of_becoming_a_hold(self):
        self.rig.lift["m_FloatCurves"] = [morph("Right", 3, 100, "Missing")]
        with self.assertRaisesRegex(ValueError, r"Lift\.anim.*Right\.blendShape\.Missing.*unbound-float-curve"):
            self.rig.compile()
        self.assertFalse((self.rig.root / "out").exists())

    def test_unresolved_transform_preserves_clock_only_in_diagnostic_mode(self):
        self.rig.lift = {"m_Name": "Lift", "m_PositionCurves": [
            {"path": "Absent", "curve": {"m_Curve": [
                {"time": 0, "value": {"x": 2}, "inSlope": {}, "outSlope": {}},
                {"time": 2, "value": {"y": 4}, "inSlope": {}, "outSlope": {}}]}}],
            "m_AnimationClipSettings": {"m_StopTime": 3}}
        with self.assertRaisesRegex(ValueError, "unresolved-animation-node"):
            self.rig.compile()
        output, report = self.rig.compile(strict=False)
        self.assertIn("clock-only-clip", {d["reason"] for d in report["diagnostics"]})
        gltf = read(output / "mesh-71.gltf")
        sampler, = gltf["animations"][1]["samplers"]
        np.testing.assert_equal(values(gltf, sampler["input"]).ravel(), [0, 3])
        self.assertEqual(np.ptp(values(gltf, sampler["output"]), axis=0).max(), 0)
