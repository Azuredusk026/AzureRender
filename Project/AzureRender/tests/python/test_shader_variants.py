"""Check the configured runtime catalog against the renderer's legal requests."""
import engine_paths
import itertools
import json
from pathlib import Path
import sys
import unittest


# CTest supplies the actual catalog and probe outputs for its configuration.
# Standalone discovery uses the configured build instead of command-line arguments.
config = engine_paths.BUILD / "shader-reload.json"
probe_outputs = None


class ShaderVariants(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.catalog = json.loads(config.read_bytes())
        cls.programs = cls.catalog["programs"]
        cls.outputs = {program["output"]: program for program in cls.programs}

    def test_only_runtime_programs_participate_in_reload(self):
        self.assertIs(self.catalog["completeCatalog"], True)
        self.assertEqual(len(self.outputs), len(self.programs))
        self.assertEqual(len(self.outputs), self.catalog["maximumPrograms"])
        self.assertLessEqual(len(self.outputs), 1024)
        for name in self.outputs:
            self.assertNotIn("_test.", name)
            self.assertNotIn("multisample_probe.", name)
            self.assertNotIn("gerstner_probe.", name)
        if probe_outputs is not None:
            probes = Path(self.catalog["binaryRoot"]) / "probes"
            self.assertIn(probes / "surface_response_test.comp.spv", probe_outputs)
            self.assertEqual(len(probe_outputs), len(set(probe_outputs)))
            for program in probe_outputs:
                self.assertEqual(program.parent, probes)
                self.assertNotIn(program.name, self.outputs)

    def test_projected_history_has_only_the_two_texture_binding_modes(self):
        history = {p["output"] for p in self.programs
                   if "AZURE_PROJECTED_HISTORY_LAYER=1" in p["defines"]}
        self.assertEqual(history, {"character_projected_history.frag.spv",
                                   "character_projected_history_bindless.frag.spv"})

    def test_fullscreen_triangle_is_shared(self):
        self.assertIn("fullscreen_triangle.vert.spv", self.outputs)
        self.assertFalse({"blackhole.vert.spv", "inner_outline.vert.spv"} & self.outputs.keys())

    def test_outline_coverage_requires_projected_materials(self):
        covered = [p for p in self.programs if p["source"] == "outline.frag"
                   and "AZURE_INDEPENDENT_COVERAGE=1" in p["defines"]]
        expected = {"outline_view_scaled" + binding + samples + "_coverage" + uv + ".frag.spv"
                    for binding, samples, uv in itertools.product(("", "_bindless"), ("", "_samples"),
                                                                  ("", "_uvquad"))}
        self.assertEqual({p["output"] for p in covered}, expected)
        self.assertTrue(all("AZURE_VIEW_SCALED_OUTLINE=1" in p["defines"] for p in covered))
        self.assertTrue({"outline.frag.spv", "outline_samples.frag.spv"} <= self.outputs.keys())

    def test_unused_clear_kernel_is_not_a_runtime_requirement(self):
        self.assertNotIn("clear.comp.spv", self.outputs.keys())
        self.assertIn("shadow_history_clear.comp.spv", self.outputs)

    def test_shared_lighting_restricts_opaque_programs(self):
        entries = {p["output"]: p for p in self.programs if "AZURE_MSAA_SHARED_LIGHTING=1" in p["defines"]}
        expected = {key.replace("_early", "_early_shared"): p for key, p in self.outputs.items()
                    if key.startswith("mesh") and key.endswith(("_early.frag.spv", "_early_lighting.frag.spv"))}
        if not entries:
            self.assertGreater(len(self.outputs) + 32 + 1, 1024)
            return
        self.assertEqual(len(entries), 32)
        self.assertEqual(entries.keys(), expected.keys())
        for output, base in expected.items():
            self.assertEqual(entries[output]["source"], "mesh.frag")
            self.assertCountEqual(entries[output]["defines"], base["defines"] + ["AZURE_MSAA_SHARED_LIGHTING=1"])

    def test_runtime_material_families(self):
        # Scene and snapshot share resource and lighting policies. Hair requires
        # those variants too, but it never requests early depth or multisampling.
        choices = itertools.product((False, True), repeat=8)
        for snapshot, hair, shadow, indexed, clipmap, field, lighting, coverage in choices:
            base = "character_snapshot" if snapshot else "mesh"
            prefix = (base + ("_integral" if hair else "") + ("_object" if shadow else "")
                      + ("_bindless" if indexed else ""))
            for samples, early in ((False, False), (True, False), (False, True)):
                if hair and (samples or early):
                    continue
                suffix = (("_samples" if samples else "") + ("_clipmap" if clipmap else "")
                          + ("_field" if field else "") + ("_early" if early else "")
                          + ("_lighting" if lighting else "") + ("_coverage" if coverage else ""))
                output = prefix + suffix + ".frag.spv"
                self.assertIn(output, self.outputs)
                shader = self.outputs[output]
                self.assertEqual(shader["source"], "mesh.frag")
                expected = {name + "=1" for enabled, name in (
                    (snapshot, "AZURE_OPAQUE_SNAPSHOT"),
                    (hair, "AZURE_HAIR_PIXEL_INTEGRAL"), (shadow, "AZURE_OBJECT_SHADOW"),
                    (indexed, "AZURE_BINDLESS"), (samples, "AZURE_GEOMETRY_SAMPLES"),
                    (clipmap, "AZURE_IRRADIANCE_CLIPMAP"), (field, "AZURE_PROBE_FIELD"),
                    (early, "AZURE_ORDINARY_EARLY_DEPTH"),
                    (lighting, "AZURE_EXTENDED_MATERIAL_LIGHTING"),
                    (coverage, "AZURE_INDEPENDENT_COVERAGE")) if enabled}
                self.assertCountEqual(shader["defines"], expected, output)


if __name__ == "__main__":
    config = Path(sys.argv.pop(1))
    probe_outputs = None
    if "--probe-outputs" in sys.argv:
        index = sys.argv.index("--probe-outputs")
        probe_outputs = [Path(item) for item in sys.argv[index + 1:]]
        del sys.argv[index:]
    unittest.main()
