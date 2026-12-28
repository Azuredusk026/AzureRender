"""Screen input contracts with synthetic source metadata and local PNGs."""
from copy import deepcopy
from hashlib import sha256
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

from unity_scenario_effects import scenario_effect_options


class ScreenOptions(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.content = {}
        self.images = {}
        materials = {}
        for kind, sizes in (("chromatic", [(256, 256), (64, 1)]), ("blackout", [(32, 32), (64, 1), (32, 32)]),
                            ("noise", [(64, 1)]), ("glitch", [(64, 1)]),
                            ("move", [(1, 32), (64, 1), (32, 18), (32, 1)])):
            textures = []
            for i, (w, h) in enumerate(sizes):
                name = f"{w}-{h}"
                f = self.assets / (name + ".png")
                f.write_bytes(b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" + struct.pack(">II", w, h) + bytes(9))
                self.images[name] = f
                textures.append({str(i): {"m_Texture": {"guid": name}}})
            floats = {"_Ratio": 0, "_Unstable": 0, "_FilamentScale": 5, "_Rage": .12, "_BlindBottom": 3,
                      "_BlindTop": 10, "_Length": .1, "_Speed": 2, "_DotScale": 5}
            obj = {"m_SavedProperties": {"m_Floats": [floats], "m_TexEnvs": textures}}
            materials[kind] = self.declare(kind+".mat", "Material", obj)
        base = dict.fromkeys("xyz", 0)
        keys = [{"value": dict(base, x=angle), "time": t, "inSlope": base, "outSlope": base}
                for angle, t in ((0, 0), (20, 1), (0, 2))]
        keys[0]["outSlope"] = dict(base, x="-Infinity")
        curve = {"m_EulerCurves": [{"path": "Parent/Camera", "curve": {"m_Curve": keys}}]}
        anim = self.declare("turn.anim", "AnimationClip", curve)
        self.spec = {"materials": materials, "voice": {"highPassHz": 200, "lowPassHz": 4000, "pitch": .95},
                     "camera": {"node": "cam", "clip": anim, "binding": "Parent/Camera"}}
        self.options = {"story": {"shelves": {}, "screenEffects": self.spec},
                        "mixerGraph": {"channels": {"voice": "speech"}}}

    def declare(self, name, kind, data):
        path = self.assets / name
        path.touch()
        self.content[path] = {"1": SimpleNamespace(kind=kind, data=data)}
        return path.relative_to(self.root).as_posix()

    def resolve(self, ref):
        return self.images[ref["guid"]]

    def read(self, path):
        return path.read_bytes()

    def objects(self, path):
        return self.content[path]

    def signal(self):
        keys = [
            ("_SampleTexture2D_fc3eb9bd20ef4dce869f4b9a4e738241_Texture_1_Texture2D", 32, 32),
            ("_SampleTexture2D_9a8bbd6350624cb3be701eb31003929d_Texture_1_Texture2D", 32, 18),
            ("_Texture2DAsset_ebdb0711dd254b3f9f02ff74fe7f610c_Out_0_Texture2D", 64, 1),
            ("_SampleTexture2D_7fad830e815d41658125945471180497_Texture_1_Texture2D", 32, 32),
        ]
        textures = {}
        for field, w, h in keys:
            raw = self.images[f"{w}-{h}"].read_bytes() + field.encode()
            digest = sha256(raw).hexdigest()
            path = self.root / ("screen-" + digest[:24] + ".png")
            path.write_bytes(raw)
            textures[field] = dict(asset="assets:/" + path.name, size=[w, h], sha256=digest)
        signal = dict(feature="BlackOutAdditive", shader="Shader Graphs/ScreenGlitchNoImage", start=.1, stop=0,
                      parameters=dict(_Ratio=0, _Unstable=1, _DotScale=29.71, _Length=-.2, _Speed=12),
                      colors=dict(_Color=[.2, .3, .4, 0], _Color2=[.5, .6, .7, 0]), textures=textures)
        self.options["directions"] = {"room": {"signal": signal}}
        return signal

    def test_signal_binds_two_equal_size_ramps_by_field(self):
        source = self.signal()
        before = deepcopy(self.options)
        result = scenario_effect_options(self, self.root, self.options)["storyEffects"]
        self.assertEqual(self.options, before)
        data = result["components"]["azure.screen-signal"]["data"]
        paths = [row["asset"] for row in source["textures"].values()]
        self.assertEqual(data, dict(ramp=paths[3], ramp2=paths[0], flow=paths[1], timeline=paths[2],
                                    ratio=0, unstable=1, dotScale=29.71, length=-.2, speed=12,
                                    color=[.2, .3, .4], color2=[.5, .6, .7]))
        self.assertFalse(result["components"]["azure.screen-glitch"]["data"]["cameraActive"])

    def test_signal_rejects_wrong_shape_missing_map_and_modified_payload(self):
        signal = self.signal()
        textures = signal["textures"]
        key = next(iter(textures))
        for field, value in (("feature", "BlackOut"), ("start", 0), ("stop", 1),
                             ("parameters", dict(signal["parameters"], _Length=-1.1)),
                             ("colors", dict(signal["colors"], _Color=[1, 2, 3])),
                             ("textures", {k: v for k, v in textures.items() if k != key}),
                             ("textures", {**textures, key: dict(textures[key], size=[32, 18])})):
            options = dict(self.options, directions={"room": {"signal": {**signal, field: value}}})
            with self.subTest(field=field), self.assertRaises(ValueError):
                scenario_effect_options(self, self.root, options)
        target = self.root / textures[key]["asset"].removeprefix("assets:/")
        target.write_bytes(target.read_bytes() + b"x")
        with self.assertRaises(ValueError):
            scenario_effect_options(self, self.root, self.options)

    def test_six_images_and_source_camera(self):
        before = deepcopy(self.options)
        result = scenario_effect_options(self, self.root, self.options)["storyEffects"]
        self.assertEqual(self.options, before)
        self.assertEqual(len(list(self.root.glob("screen-*.png"))), 6)
        self.assertEqual(len(result["components"]), 6)
        self.assertFalse(result["components"]["azure.screen-glitch"]["data"]["cameraActive"])
        self.assertEqual(result["plan"]["voice"]["node"], "speech")
        samples = result["plan"]["camera"]["samples"]
        self.assertEqual(len(samples), 121)
        self.assertEqual(samples[0], samples[59])
        self.assertAlmostEqual(samples[60][0], 20)
        self.assertAlmostEqual(samples[90][0], 10)
        self.assertEqual(samples[-1], samples[0])
        self.assertEqual(result, scenario_effect_options(self, self.root, self.options)["storyEffects"])

    def test_projection_blur_keeps_the_clip_and_starts_inactive(self):
        keys = [dict(time=t, value=v, incoming=0, outgoing=0, step=t == 0, holdPrevious=False)
                for t, v in ((0, .6), (.5, .4), (3, 0))]
        volume = dict(duration=3, keys=keys, blurIntensity=2.6)
        self.options["directions"] = {"projection": {"opening": {"volume": volume}}}
        result = scenario_effect_options(self, self.root, self.options)["storyEffects"]
        layer = result["components"]["azure.screen-blur"]
        self.assertEqual(layer["data"], {"radius": 2.6, "weight": 0})
        self.assertEqual(result["plan"]["camera"]["blur"], dict(duration=3, keys=keys))
        self.assertNotIn("blur", self.spec["camera"])
        keys[1]["time"] = 0
        with self.assertRaisesRegex(ValueError, "blur"):
            scenario_effect_options(self, self.root, self.options)

    def test_rejects_ambiguous_sources_without_partial_output(self):
        other = self.assets / "different.png"
        other.write_bytes(self.images["32-32"].read_bytes()+b"x")
        self.images["replacement"] = other
        src = self.content[self.assets / "blackout.mat"]["1"].data
        src["m_SavedProperties"]["m_TexEnvs"][2]["2"]["m_Texture"]["guid"] = "replacement"
        with self.assertRaisesRegex(ValueError, "Ambiguous"):
            scenario_effect_options(self, self.root, self.options)
        self.assertFalse(list(self.root.glob("screen-*.png")))

    def test_requires_voice_and_explicit_bindings(self):
        self.assertEqual(scenario_effect_options(self, self.root, {}), {})
        self.options.pop("mixerGraph")
        with self.assertRaisesRegex(ValueError, "voice"):
            scenario_effect_options(self, self.root, self.options)

    def test_refuses_crossed_filter_and_invalid_curve(self):
        self.spec["voice"]["lowPassHz"] = 100
        with self.assertRaisesRegex(ValueError, "passband"):
            scenario_effect_options(self, self.root, self.options)
        self.spec["voice"]["lowPassHz"] = 3000
        self.spec["camera"]["binding"] = "Elsewhere"
        with self.assertRaisesRegex(ValueError, "camera"):
            scenario_effect_options(self, self.root, self.options)
