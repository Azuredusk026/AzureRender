"""Independent fixtures for named texture and constant-buffer bindings in a Unity pixel program."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class SkyProgramTests(unittest.TestCase):
    # Neither shader IDs, register order, constants nor line numbers match a specific Unity project.
    def example(self):
        textures = {"t8": "FX_StarMap", "t7": "FX_GalaxyVariationMap", "t2": "_GalaxyMap"}
        colors = {"cb4[23]": "_GalaxyColor2", "cb4[27]": "_GalaxyColor3", "cb4[26]": "FX_GalaxyColor1"}
        lines = [
            "ps_5_0", "mul r1.yw, v7.xxyy, l(0, 5, 0, 5)",
            "sample r0.xyzw, r1.ywyy, t8.xyzw, s2",
            "mul r9.xy, r1.xyxy, l(37, 37, 0, 0)",
            "sample r9.xyzw, r9.xyxx, t2.xyzw, s5",
        ]
        for tile, address in ((9, 27), (7, 26), (3, 23)):
            lines.extend([f"mad r3.xyzw, r5.xyxy, l({tile}, {tile}, 8, 8), r2.wzyx",
                          "sample r3.xyzw, r3.xyxx, t7.xyzw, s3",
                          "mov r6.xy, r2.zzzz",
                          f"mad r0.xyz, cb4[{address}].xyzx, r3.xxxx, r0.xyzx"])
        return lines, textures, colors

    def test_follows_sample_operands_and_color_consumers(self):
        from unity_sky_program import frequencies
        self.assertEqual(frequencies(*self.example()), {"starTiling": 5, "galaxyTiling": [7, 3, 9]})

    def test_partial_overwrite_and_nonuniform_uv_are_not_guessed(self):
        from unity_sky_program import frequencies
        lines, textures, colors = self.example()
        lines.insert(2, "mov r1.w, v3.y")
        with self.assertRaises(ValueError):
            frequencies(lines, textures, colors)
        lines, textures, colors = self.example()
        lines[1] = "mul r1.yw, v7.xxyy, l(0, 5, 0, 4)"
        with self.assertRaises(ValueError):
            frequencies(lines, textures, colors)

    def test_ambiguous_and_stale_color_uses_fail(self):
        from unity_sky_program import frequencies
        lines, textures, colors = self.example()
        with self.assertRaises(ValueError):
            frequencies(lines + ["mul r9.xyz, r3.xxxx, cb4[27].xyzx"], textures, colors)
        lines.insert(-1, "mov r3.x, v5.x")
        with self.assertRaises(ValueError):
            frequencies(lines, textures, colors)

    def test_program_table_uses_the_declared_blob_and_checks_each_boundary(self):
        from unity_shader_program import fragment
        dxbc = b"DXBC" + bytes(20) + struct.pack("<II", 32, 0)
        raw = struct.pack("<I6I", 2, 28, 4, 0, 32, len(dxbc) + 1, 0) + b"test!" + dxbc
        self.assertEqual(fragment(raw, 1), dxbc)
        for blob, index in ((raw, 0), (raw, 2), (raw, -1), (raw[:-1], 1), (raw[:3], 0),
                            (raw[:-8] + struct.pack("<II", 999, 0), 1)):
            with self.subTest(index=index), self.assertRaises(ValueError):
                fragment(blob, index)

    def test_reflection_resolves_named_texture_and_constant_buffer_slots(self):
        from unity_shader_program import bindings
        names = [("FX_StarMap", 17), ("Skin", 6), ("FX_GalaxyColor2", 32)]
        table = {"m_TextureParams": [{"m_NameIndex": 17, "m_Index": 3}],
                 "m_ConstantBuffers": [{"m_NameIndex": 6, "m_VectorParams": [{"m_NameIndex": 32, "m_Index": 240}]}],
                 "m_ConstantBufferBindings": [{"m_NameIndex": 6, "m_Index": 5}]}
        self.assertEqual(bindings(names, table), ({"t3": "FX_StarMap"}, {"cb5[15]": "FX_GalaxyColor2"}))

    def test_request_is_project_scoped_and_cached_per_shader(self):
        from unittest.mock import patch
        from unity_sky_program import SkyPrograms
        from unity_source import Project
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as temp:
            assets = Path(temp) / "Assets"
            assets.mkdir()
            (assets / "sky.bundle").write_bytes(b"bundle")
            project = Project(temp)
            with self.assertRaises(ValueError):
                SkyPrograms(project, "../bad.bundle").resolve("Sky")
            compiled = SkyPrograms(project, "Assets/sky.bundle")
            with patch("unity_sky_program.inspect_program", return_value={"parameters": {"starTiling": 2}}) as job:
                a = compiled.resolve("RecoveryFallback/Cloud/Sky")
                b = compiled.resolve("Cloud/Sky")
                self.assertEqual(a, b)
                self.assertEqual(job.call_count, 1)
                self.assertEqual(job.call_args.args[:2], (b"bundle", "Cloud/Sky"))
                self.assertIn("Assets/sky.bundle", project.dependencies)
