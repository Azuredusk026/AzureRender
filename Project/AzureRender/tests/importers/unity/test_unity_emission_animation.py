"""Source-controlled renderer emission curves, independent of any shipped scene."""
from copy import deepcopy
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace as Struct
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
import yaml
from unity_source import Project
from unity_equipment_assets import SurfaceLibrary, material_key
from unity_emission_animation import emission_track, apply_track, resolve_clip


def channel(axis, *points, path=""):
    args = [{"time": str(t), "value": str(v), "inSlope": str(m), "outSlope": str(m)}
            for t, v, m in points]
    return {"attribute": "material._EmissionColor." + axis, "path": path, "classID": "23",
            "curve": {"m_Curve": args}}


def motion():
    return {"m_AnimationClipSettings": {"m_StartTime": "0", "m_StopTime": "2", "m_LoopTime": "1"},
            "m_FloatCurves": [channel("b", (0, .75, 0), (2, .25, 0)),
                              channel("r", (0, 0, 0), (2, 1, 0)),
                              channel("g", (0, 1, 0), (1, 0, 0), (2, 1, 0)),
                              channel("a", (0, 1, 0), (2, 1, 0)),
                              channel("r", (0, .3, 0), (2, .2, 0), path="other")]}


def surface():
    return {"emissiveFactor": [.1, .2, .3], "emissiveTexture": {"index": 1},
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}},
            "extras": {"azureRenderMaterial": {"schemaVersion": 2, "stylizedToon": {"asUnlit": .2}},
                       "unityLilToon": {"floats": {"_UseEmission": 1, "_EmissionBlend": .6},
                                        "colors": {"_EmissionColor": [.7, .4, .8, 1]}}}}


class ColorTracks(unittest.TestCase):
    def test_union_knots_preserves_original_hermite_tangents_and_alpha(self):
        clip = motion()
        before = deepcopy(clip)
        track = emission_track(clip, "23")
        self.assertEqual(clip, before)
        self.assertEqual(track["colorSpace"], "srgb")
        self.assertEqual(track["interpolation"], "cubicSpline")
        self.assertTrue(track["loop"])
        start, mid, end = track["keys"]
        self.assertEqual([start["time"], mid["time"], end["time"]], [0, 1, 2])
        self.assertEqual(mid["value"], [.5, 0, .5])
        self.assertEqual(mid["inSlope"], [.75, 0, -.375])
        self.assertEqual(mid["outSlope"], [.75, 0, -.375])
        self.assertEqual(end["value"], [1, 1, .25])
        self.assertEqual(json.loads(json.dumps(track, allow_nan=False)), track)

    def test_only_bound_renderer_and_exact_channel(self):
        clip = motion()
        self.assertIsNone(emission_track(clip, "137"))
        for row in clip["m_FloatCurves"]:
            row["path"] = "Sibling"
        self.assertIsNone(emission_track(clip, "23"))
        for row in clip["m_FloatCurves"]:
            row.update(path="", attribute="material._OtherEmissionColor.r")
        self.assertIsNone(emission_track(clip, "23"))

    def test_partial_time_span_holds_endpoints_and_missing_alpha_uses_rgb(self):
        clip = motion()
        clip["m_AnimationClipSettings"]["m_LoopTime"] = "0"
        clip["m_FloatCurves"] = [channel(k, (.25, .1, 1), (1.75, .9, -.5)) for k in "rgb"]
        track = emission_track(clip, "23")
        self.assertFalse(track["loop"])
        start, left, right, end = track["keys"]
        self.assertEqual((start["time"], end["time"]), (0, 2))
        self.assertEqual(start["value"], left["value"])
        self.assertEqual(end["value"], right["value"])
        self.assertEqual(left["inSlope"], right["outSlope"])
        self.assertEqual(left["inSlope"], [0, 0, 0])
        self.assertEqual(left["outSlope"], [1, 1, 1])

    def test_malformed_tracks_and_varying_alpha_are_not_approximated(self):
        variants = []
        for k, v in [("weightedMode", 1), ("value", "NaN"), ("value", "1.01"), ("outSlope", "4097")]:
            clip = motion()
            clip["m_FloatCurves"][0]["curve"]["m_Curve"][0][k] = v
            variants.append(clip)
        for index, field, value in [(3, "value", .25), (3, "inSlope", -.1)]:
            clip = motion()
            clip["m_FloatCurves"][index]["curve"]["m_Curve"][-1][field] = value
            variants.append(clip)
        clip = motion()
        clip["m_FloatCurves"].append(clip["m_FloatCurves"][0])
        variants.append(clip)
        clip = motion()
        clip["m_FloatCurves"][0] = channel("b", *((i/256, .5, 0) for i in range(257)))
        variants.append(clip)
        for i, v in enumerate(variants):
            with self.subTest(case=i), self.assertRaises(ValueError):
                emission_track(v, "23")

    def test_preserve_mask_and_blend_without_multiplying_authored_color_twice(self):
        item = surface()
        before = deepcopy(item)
        curve = emission_track(motion(), "23")
        apply_track(item, curve)
        self.assertEqual(item["emissiveFactor"], [.6, .6, .6])
        self.assertEqual(item["emissiveTexture"], before["emissiveTexture"])
        extra = item["extras"]
        self.assertEqual(extra["unityLilToon"], before["extras"]["unityLilToon"])
        self.assertEqual(extra["azureRenderMaterial"]["stylizedToon"], {"asUnlit": .2, "emissionColorTrack": curve})
        for k in ("_UseEmission", "_EmissionBlend"):
            item = surface()
            item["extras"]["unityLilToon"]["floats"][k] = 0
            base = deepcopy(item)
            self.assertFalse(apply_track(item, curve))
            self.assertEqual(item, base)

    def test_separate_skin_identity_for_animated_instance_and_static_siblings(self):
        from unity_equipment import Assembly
        with TemporaryDirectory() as out:
            compiler = Struct(output=Path(out), project=object())
            record = {"guid": "c"*32, "fileID": "2100000"}
            values = {"Material": record, "MainTex": {"guid": "a"*32, "fileID": "2800000"}}
            native = {"surface": {"materials": [surface()], "textures": [{"source": 0}, {"source": 1}]},
                      "textures": {"0": {"asset": "base"}, "1": {"asset": "mask"}}}

            def file(key):
                return compiler.output / ("material-" + key + ".azurematerial")

            file(material_key(record)).write_text(json.dumps(native), encoding="utf8")
            lib = SurfaceLibrary(compiler)
            track = emission_track(motion(), "23")
            with patch.object(lib, "image", return_value="base"):
                static = lib.material(values)
                animated = lib.material(values, track)
                self.assertEqual(lib.material(values, deepcopy(track)), animated)
                other = lib.material(values, dict(track, loop=False))
                self.assertEqual(len({static, animated, other}), 3)
                self.assertEqual(static, material_key(record))
                self.assertEqual(lib.material(values), static)
                compiler.emission_tracks = {"sign": track}
                assembly = Struct(compiler=compiler, lib=lib)
                self.assertEqual(Assembly.material(assembly, {"material": values, "transform": "sign"}), animated)
                self.assertEqual(Assembly.material(assembly, {"material": values, "transform": "wall"}), static)
                self.assertIsNone(Assembly.material(assembly, {"material": None, "transform": "wall"}))
            self.assertEqual(json.loads(file(static).read_bytes()), native)
            doc = json.loads(file(animated).read_bytes())
            self.assertEqual(doc["textures"], native["textures"])
            params = doc["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
            self.assertEqual(params["stylizedToon"]["emissionColorTrack"], track)

    def test_static_hdr_normalization_is_replaced_with_source_curve(self):
        item = surface()
        item["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": 3.4}, "other": {}}
        item["extras"]["unityLilToon"]["colors"]["_EmissionColor"] = [2, 3, 2, 1]
        self.assertTrue(apply_track(item, emission_track(motion(), "23")))
        self.assertEqual(item["extensions"], {"other": {}})
        self.assertEqual(item["emissiveFactor"], [.6] * 3)

    def test_outline_binding_conflict_keeps_the_static_material(self):
        item = surface()
        item["extras"]["azureRenderMaterial"]["stylizedToon"]["outlineTex"] = {"index": 1}
        before = deepcopy(item)
        self.assertFalse(apply_track(item, emission_track(motion(), "23")))
        self.assertEqual(before, item)


class ControllerBinding(unittest.TestCase):
    def setUp(self):
        self.files = TemporaryDirectory()
        self.addCleanup(self.files.cleanup)
        root = Path(self.files.name)
        assets = root / "Assets"
        assets.mkdir()

        def write(name, guid, docs):
            path = assets / name
            blocks = []
            for code, identifier, typ, data in docs:
                blocks.append(f"--- !u!{code} &{identifier}")
                blocks.append(yaml.safe_dump({typ: data}, sort_keys=False))
            path.write_text("\n".join(blocks), encoding="utf8")
            assets.joinpath(name + ".meta").write_text("fileFormatVersion: 2\nguid: " + guid + "\n", encoding="ascii")

        write("Pulse.anim", "a"*32, [(74, 74, "AnimationClip", motion())])
        state = {"m_Name": "Cycle", "m_Transitions": [], "m_Speed": "1", "m_CycleOffset": "0",
                 "m_Motion": {"fileID": 74, "guid": "a"*32}}
        machine = {"m_ChildStates": [{"m_State": {"fileID": 4}}], "m_DefaultState": {"fileID": 4}}
        controller = {"m_AnimatorLayers": [{"m_StateMachine": {"fileID": 3}, "m_DefaultWeight": 0}]}
        write("Controller.controller", "b"*32, [(91, 2, "AnimatorController", controller),
                                              (1107, 3, "AnimatorStateMachine", machine), (1102, 4, "AnimatorState", state)])
        self.project = Project(root)
        self.ref = {"fileID": "2", "guid": "b"*32}
        self.docs = self.project.objects(assets / "Controller.controller")

    def test_renderer_bound_track_across_levels_and_equipment_without_mutating_shared_source(self):
        from unity_material_tracks import bind_tracks
        root = Path(self.files.name)
        animator = Struct(data={"m_Enabled": 1, "m_Controller": self.ref})
        owner = {"Animator": [animator], "MeshRenderer": [Struct(data={})]}
        compiler = Struct(output=root, project=self.project, components={"11": owner, "12": {"MeshRenderer": [{}]}},
                          transforms={"t1": Struct(data={"m_GameObject": {"fileID": 11}}),
                                      "t2": Struct(data={"m_GameObject": {"fileID": 12}})})
        source = {"guid": "e" * 32, "fileID": "12"}
        base = material_key(source)
        path = root / ("material-" + base + ".azurematerial")
        path.write_text(json.dumps({"surface": {"materials": [surface()]}}), encoding="utf8")
        saved = path.read_bytes()
        nodes = [{"id": name, "materialSlots": {"unity-slot-0": base}} for name in ("A", "B")]
        levels = [{"nodes": deepcopy(nodes)} for _ in range(2)]
        bindings = [{"node": name, "transform": k, "materialSlots": 1} for k, name in (("t1", "A"), ("t2", "B"))]
        first = bind_tracks(compiler, bindings, levels)
        self.assertEqual(len(first), 1)
        self.assertEqual(first[0]["clip"], "Assets/Pulse.anim")
        self.assertEqual(set(compiler.emission_tracks), {"t1"})
        variant = first[0]["asset"]
        self.assertNotEqual(variant, base)
        doc = json.loads((root / ("material-" + variant + ".azurematerial")).read_bytes())
        toon = doc["surface"]["materials"][0]["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertEqual(toon["emissionColorTrack"], compiler.emission_tracks["t1"])
        for level in levels:
            self.assertEqual(level["nodes"][0]["materialSlots"]["unity-slot-0"], variant)
            self.assertEqual(level["nodes"][1], nodes[1])
        self.assertEqual(bind_tracks(compiler, bindings, levels, first), first)
        self.assertEqual(path.read_bytes(), saved)
        animator.data["m_Enabled"] = 0
        self.assertEqual(bind_tracks(compiler, bindings, levels, first), [])
        self.assertEqual(compiler.emission_tracks, {})
        self.assertTrue(all(level["nodes"] == nodes for level in levels))
        animator.data["m_Enabled"] = 1
        path.write_text("{", encoding="utf8")
        with self.assertRaises(json.JSONDecodeError):
            bind_tracks(compiler, bindings, levels)
        self.assertTrue(all(level["nodes"] == nodes for level in levels))

    def test_unrepresentable_clip_keeps_source_and_records_one_diagnostic(self):
        from unity_material_tracks import bind_tracks
        animator = Struct(data={"m_Controller": self.ref})
        compiler = Struct(project=self.project, components={"77": {"Animator": [animator], "MeshRenderer": [{}]}},
                          transforms={"arm": Struct(data={"m_GameObject": {"fileID": 77}})})
        clip = resolve_clip(self.project, self.ref)
        clip.data["m_FloatCurves"][0]["curve"]["m_Curve"][0]["weightedMode"] = 1
        levels = [{"nodes": [{"id": "plate", "materialSlots": {"unity-slot-0": "unchanged"}}]}]
        original = deepcopy(levels)
        rows = [{"node": "plate", "transform": "arm", "materialSlots": 1}]
        self.assertEqual(bind_tracks(compiler, rows, levels), [])
        self.assertEqual(levels, original)
        warning, = self.project.warnings
        self.assertEqual(warning["source"], "Assets/Pulse.anim")
        self.assertIn("Weighted", warning["reason"])

    def test_resolves_stable_default_state_from_source_references(self):
        clip = resolve_clip(self.project, self.ref)
        self.assertEqual(clip.kind, "AnimationClip")
        self.assertEqual(clip.path.name, "Pulse.anim")
        self.assertEqual(len(emission_track(clip.data, "23")["keys"]), 3)
        self.assertIn("Assets/Pulse.anim", self.project.dependencies)

    def test_dynamic_or_conditional_graph_does_not_become_a_global_track(self):
        state = self.docs["4"].data
        for change in ({"m_SpeedParameterActive": "1"}, {"m_Speed": "-1"}, {"m_Transitions": [{"fileID": "7"}]}):
            with self.subTest(change=change), patch.dict(state, change):
                self.assertIsNone(resolve_clip(self.project, self.ref))
        machine = self.docs["3"].data
        with patch.dict(machine, {"m_AnyStateTransitions": [{"fileID": "9"}]}):
            self.assertIsNone(resolve_clip(self.project, self.ref))
