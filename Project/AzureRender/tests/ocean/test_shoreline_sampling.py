"""Check the ocean depth sampling contract in unoptimized SPIR-V."""

from pathlib import Path
import os
import re
import shutil
import subprocess
import unittest


def tool(name):
    binary = shutil.which(name)
    if binary:
        return binary
    return Path(os.environ["VULKAN_SDK"]) / "Bin" / name


def assembly(stage, interface=False):
    shaders = Path(__file__).resolve().parents[2] / "shaders"
    source = shaders / "features/ocean" / f"ocean_surface.{stage}"
    flags = ["-DAZURE_OCEAN_INTERFACE=1"] if interface else []
    module = subprocess.check_output([tool("glslc"), f"-I{shaders}", *flags, source, "-o", "-"])
    subprocess.run([tool("spirv-val"), "--target-env", "vulkan1.3",
                    "--relax-block-layout", "-"], input=module, check=True)
    return subprocess.check_output([tool("spirv-dis"), "-"], input=module).decode()


def function(code, name):
    match = re.search(rf"^%{name}_\w* = OpFunction .*?OpFunctionEnd", code, re.M | re.S)
    if not match:
        raise AssertionError(f"Missing function {name}")
    return match.group()


class ShorelineSampling(unittest.TestCase):
    def test_fragment_reuses_contact_taps(self):
        code = assembly("frag")
        contact = function(code, "waterline")
        bed = function(code, "shadeShoreline")
        self.assertEqual(contact.count("OpImageRead "), 3)
        self.assertEqual(contact.count(" Cross "), 1)
        self.assertEqual(contact.count(" InverseSqrt "), 1)
        self.assertEqual(contact.count("OpFunctionCall %v3float %opaqueHit_"), 3)
        self.assertEqual(contact.count(" SMin "), 2)
        self.assertNotIn("OpImageRead ", bed)
        self.assertNotIn("%opaqueHit_", bed)
        self.assertNotIn(" Cross ", bed)
        self.assertEqual(function(code, "shallowTransmission").count("OpImageRead "), 1)

    def test_interface_uses_the_same_contact_snapshot(self):
        code = assembly("frag", interface=True)
        self.assertEqual(function(code, "waterline").count("OpImageRead "), 3)
        query = function(code, "interfaceHit")
        self.assertEqual(query.count("OpImageRead "), 1)
        self.assertEqual(query.count("OpLoopMerge "), 1)
        self.assertEqual(function(code, "upperTransmission").count("OpFunctionCall %v4float %interfaceHit_"), 1)
        self.assertEqual(function(code, "lowerInterface").count("OpFunctionCall %v4float %interfaceHit_"), 2)

    def test_vertex_uses_projected_contact(self):
        code = assembly("vert")
        self.assertEqual(function(code, "waterline").count("OpImageRead "), 3)
        self.assertNotIn("ShoreSample", code)
        self.assertNotIn("gl_FragCoord", code)


if __name__ == "__main__":
    unittest.main()
