"""Check the main pass depth policy in preprocessed production shaders."""
import engine_paths
import re
import subprocess
import unittest


SHADER = engine_paths.ROOT / "shaders/mesh.frag"
GLSLC = engine_paths.compiler("Vulkan_GLSLC_EXECUTABLE", "glslc")

# The additive replay gate consumes a color sentinel, independent of depth.
# Match its entire alpha-mode guard so any other early discard stays visible.
ADDITIVE_REPLAY = re.compile(
    r"if\(\([^;{}]*material\.alphaMode\)+==2&&material\.alphaCutoff<0\.0\)\{"
    r"floatreceiver=texelFetch\(opaqueSceneColor,ivec2\(gl_FragCoord\.xy\),0\)\.a;"
    r"if\(receiver!=-0\.25&&receiver!=1\.25&&receiver!=2\.25\)discard;\}"
)


class MaterialViewCoverageTests(unittest.TestCase):
    def test_snapshot_depth_rejection_is_limited_to_shared_alpha(self):
        for coverage in (False, True):
            with self.subTest(independent_coverage=coverage):
                flags = ["-DAZURE_COMPUTED_MATERIAL_VIEW=1",
                         "-DAZURE_FRAGMENT_QUAD_OPERATIONS=1", "-DAZURE_BINDLESS=1"]
                if coverage:
                    flags.append("-DAZURE_INDEPENDENT_COVERAGE=1")
                output = subprocess.check_output(
                    [GLSLC, "--target-env=vulkan1.1", "-E", *flags, str(SHADER)],
                    text=True, encoding="utf-8")
                main = "".join(output.split()).rsplit("voidmain()", 1)[-1]
                self.assertIn("prepareShadowReceiver();", main)
                before, after = main.split("prepareShadowReceiver();", 1)
                before, replay_count = ADDITIVE_REPLAY.subn("", before)
                self.assertEqual(replay_count, 1)
                if coverage:
                    self.assertNotIn("overlaySceneDepth", before)
                    self.assertNotIn("quadDepthVisible", before)
                    self.assertNotIn("discard;", before)
                    self.assertIn("coverageAlpha<material.alphaCutoff", after)
                else:
                    self.assertIn("if(quadDepthVisible==0u)discard;", before)
                    self.assertIn("baseColor.a<material.alphaCutoff", after)


if __name__ == "__main__":
    unittest.main()
