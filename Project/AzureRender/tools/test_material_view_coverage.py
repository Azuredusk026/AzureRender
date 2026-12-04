"""Check the main pass depth policy in preprocessed production shaders."""
from pathlib import Path
import subprocess
import unittest


SHADER = Path(__file__).resolve().parents[1] / "shaders/mesh.frag"


class MaterialViewCoverageTests(unittest.TestCase):
    def test_snapshot_depth_rejection_is_limited_to_shared_alpha(self):
        for coverage in (False, True):
            with self.subTest(independent_coverage=coverage):
                flags = ["-DAZURE_COMPUTED_MATERIAL_VIEW=1",
                         "-DAZURE_FRAGMENT_QUAD_OPERATIONS=1", "-DAZURE_BINDLESS=1"]
                if coverage:
                    flags.append("-DAZURE_INDEPENDENT_COVERAGE=1")
                output = subprocess.check_output(
                    ["glslc", "--target-env=vulkan1.1", "-E", *flags, str(SHADER)],
                    text=True, encoding="utf-8")
                main = "".join(output.split()).rsplit("voidmain()", 1)[-1]
                self.assertIn("prepareShadowReceiver();", main)
                before, after = main.split("prepareShadowReceiver();", 1)
                if coverage:
                    self.assertNotIn("discard;", before)
                    self.assertIn("coverageAlpha<material.alphaCutoff", after)
                else:
                    self.assertIn("if(quadDepthVisible==0u)discard;", before)
                    self.assertIn("baseColor.a<material.alphaCutoff", after)


if __name__ == "__main__":
    unittest.main()
