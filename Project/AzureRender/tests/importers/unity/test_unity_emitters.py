"""Validate source-driven configuration before handing it to the native emitter importer."""
import sys
from pathlib import Path
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))


class Emitters(unittest.TestCase):
    def setUp(self):
        self.shader = "Example/Unlit"
        self.rule = {"shaders": {self.shader: {"texture": "_Paint", "pulseProperty": "_Amplitude"}},
                     "overlayShaders": [self.shader], "maximumBurst": 24}
        draws = [{"enabled": True, "emitter": str(n), "materials": ["star"],
                  "particle": {"lengthInSec": delay}} for n, delay in enumerate([4, 6])]
        draws.extend([{"enabled": False, "emitter": "stale", "materials": []},
                      {"enabled": True, "materials": ["mist"]}])
        self.zones = {"Noon": {"renderers": draws}, "Stage": {"renderers": draws}}
        self.materials = {key: {"name": key + ".mat", "shaderName": self.shader, "properties": {
            "m_Floats": [{"_DstBlend": mode}, {"_Amplitude": .17}],
            "m_TexEnvs": [{"_EmissionMap": {"m_Texture": {"fileID": 0}}}]}}
                          for key, mode in (("mist", 10), ("star", 1))}

    def build(self, timelines=None):
        from unity_emitters import emitter_rules
        return emitter_rules(self.zones, self.materials, {"noon"}, timelines or {}, self.rule)

    def test_discovers_mapped_materials_excludes_periods_and_uses_the_timeline_clock(self):
        result = self.build({"Stage": {"duration": 12}})
        self.assertEqual(set(result), {"Stage"})
        item = result["Stage"]
        self.assertEqual(item["duration"], 12)
        self.assertTrue(item["clock"])
        self.assertEqual(item["maximumBurst"], 24)
        self.assertEqual(item["materials"]["star.mat"], {"shader":self.shader, "texture":"_Paint",
                         "composite":"additive", "pulse":[.17,.17,.17]})
        self.assertEqual(item["overlays"]["mist.mat"]["composite"], "alpha")
        self.assertEqual(self.build()["Stage"]["duration"], 6)

    def test_no_silent_partial_view_or_ambiguous_names(self):
        self.rule["shaders"].clear()
        with self.assertRaisesRegex(ValueError, "shader"):
            self.build()
        self.setUp()
        self.materials["second"] = dict(self.materials["star"])
        self.zones["Stage"]["renderers"][0]["materials"] = ["second"]
        with self.assertRaisesRegex(ValueError, "material"):
            self.build()

    def test_only_declared_input_limitations_can_be_deferred(self):
        from unity_emitters import compile_emitters
        policy = self.build()
        with patch("unity_window_particles.plan_particles", side_effect=ValueError("Unsupported atlas")):
            with self.assertRaisesRegex(ValueError, "Unsupported atlas"):
                compile_emitters(None,self.zones,self.materials,{},policy,{})
            with self.assertRaisesRegex(ValueError, "Unsupported atlas"):
                compile_emitters(None,self.zones,self.materials,{},policy,{"Stage":"Another limitation"})
            value, report = compile_emitters(None,self.zones,self.materials,{},policy,{"Stage":"Unsupported atlas"})
            self.assertIsNone(value)
            self.assertEqual(report["pending"], {"Stage":"Unsupported atlas"})
        with patch("unity_window_particles.plan_particles", return_value={"slots":17}):
            value, report = compile_emitters(None,self.zones,self.materials,{},policy,{"Stage":"Unsupported atlas"})
            self.assertEqual(value["slots"],17)
            self.assertEqual(report["pending"],{})
            self.assertEqual(report["groups"],["Stage"])
