"""Synthetic Unity reflection probes through the public scene compiler."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

import numpy as np
from PIL import Image
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from compile import compile_project


WORK = None
SCENE = {"fileID": 102900000, "guid": "a" * 32}
LIGHTING = {"fileID": 112000000, "guid": "b" * 32}
CUBE = {"fileID": 8900000, "guid": "c" * 32}
OTHER = {"fileID": 8900000, "guid": "d" * 32}
SETTINGS = (157, 10, "LightmapSettings", {"m_LightingDataAsset": LIGHTING})


def documents(rows):
    return "".join(f"--- !u!{kind_id} &{key}\n" + yaml.safe_dump({kind: data}, sort_keys=False)
                   for kind_id, key, kind, data in rows)


def probe(key=23, **fields):
    return [(1, key-2, "GameObject", {"m_Name": f"Probe {key}"}),
            (4, key-1, "Transform", {
                "m_GameObject": {"fileID": key-2}, "m_LocalPosition": {"x": 1, "y": 2, "z": 3},
                "m_LocalScale": {"x": 2, "y": 1, "z": 3}, "m_LocalRotation": {"w": 1}}),
            (215, key, "ReflectionProbe", {
                "m_GameObject": {"fileID": key-2}, "m_Mode": 0,
                "m_BoxSize": {"x": 4, "y": 6, "z": 8}, "m_BoxOffset": {"x": 2, "y": 3, "z": 4},
                "m_BoxProjection": 1, "m_IntensityMultiplier": 1.25, "m_BlendDistance": .5, **fields})]


def identity(key, instance=0):
    return {"targetObject": key, "targetPrefab": instance}


class UnityReflectionTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=WORK, prefix="probe-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.assets = self.root / "source" / "Assets"
        self.assets.mkdir(parents=True)

    def asset(self, name, ref, content, **meta):
        path = self.assets / name
        path.write_bytes(content if isinstance(content, bytes) else content.encode())
        (self.assets / (name + ".meta")).write_text(yaml.safe_dump({"guid": ref["guid"], **meta}), encoding="utf-8")
        return path

    def image(self, pixels, ref=CUBE, **importer):
        path = self.asset(ref["guid"][0] + ".png", ref, b"", TextureImporter=importer)
        Image.fromarray(pixels).save(path)
        return path

    def table(self, refs, ids=None, **extra):
        data = {"m_Scene": SCENE, "m_BakedReflectionProbeCubemaps": refs, **extra}
        if ids is not None:
            data["m_BakedReflectionProbes"] = ids
        self.asset("Lighting.asset", LIGHTING, documents([(1120, LIGHTING["fileID"], "LightingDataAsset", data)]))

    def compile(self, rows, name="out", strict=True):
        self.asset("Room.unity", SCENE, documents(rows))
        out = self.root / name
        report = compile_project(self.assets.parent, "Assets/Room.unity", out, strict=strict)
        level = json.loads((out / "assets/scene.azurelevel").read_text(encoding="utf-8"))
        return level, report

    def texture(self, binding, name="out"):
        self.assertTrue(binding["texture"].startswith("assets:/"))
        return (self.root / name / "assets" / binding["texture"][8:]).read_bytes()

    def cube(self, binding, side, name="out"):
        raw = self.texture(binding, name)
        self.assertEqual(raw[:20], b"AZENV002" + struct.pack("<III", side, side, 1))
        self.assertEqual(len(raw), 20 + 6 * side * side * 8)
        return np.frombuffer(raw, dtype="<f2", offset=20).reshape(6, side, side, 4)

    def test_external_table_links_component_and_preserves_box(self):
        self.table([CUBE], [identity(23)])
        self.image(np.full((2, 12, 3), 128, np.uint8), textureShape=2, generateCubemap=5, mipmaps={"sRGBTexture": 1})
        level, report = self.compile([*probe(), SETTINGS])
        binding = level["reflectionProbe"]
        self.assertEqual(binding["version"], 2)
        self.assertEqual(binding["capturePosition"], [1, 2, -3])
        self.assertEqual(binding["center"], [5, 5, -15])
        self.assertEqual(binding["halfExtents"], [4, 3, 12])
        self.assertEqual((binding["boxProjection"], binding["intensity"], binding["blendDistance"]), (True, 1.25, .5))
        pixels = self.cube(binding, 2)
        np.testing.assert_allclose(pixels[..., :3], .2158605, atol=1e-4)
        np.testing.assert_array_equal(pixels[..., 3], 1)
        records = {r["type"]: r for r in report["environment"]}
        self.assertEqual(records["LightingDataAsset"]["reflectionProbeTable"], {"rows": 1, "applied": 1})
        self.assertEqual(records["ReflectionProbe"]["binding"], binding)
        self.assertIn("Assets/c.png.meta", report["dependencies"])
        self.assertIn("Assets/Lighting.asset", report["dependencies"])
        self.assertEqual(report["outputs"]["assets/" + binding["texture"][8:]],
                         hashlib.sha256(self.texture(binding)).hexdigest())
        reordered, second = self.compile([SETTINGS, *probe()], "again")
        self.assertEqual(level["reflectionProbe"], reordered["reflectionProbe"])
        self.assertEqual(report["outputs"], second["outputs"])

    def test_every_texel_matches_engine_direction_for_all_layouts(self):
        # Encode Unity direction in RGB and a distinct linear alpha at every texel.
        v, u = np.mgrid[-1:2, -1:2]
        d = np.full_like(u, 3)
        directions = np.array([(d, -v, -u), (-d, -v, u), (u, d, v),
                               (u, -d, -v), (u, -v, d), (-u, -v, -d)]).transpose(0, 2, 3, 1)
        faces = np.empty((6, 3, 3, 4), np.uint8)
        faces[..., :3] = 120 + 30 * directions
        faces[..., 3] = 120 + (directions * [1, 5, 25]).sum(axis=-1)
        # Atlas nets unfold at +Z. The bottom of the vertical net meets -Y.
        empty = np.zeros_like(faces[0])
        px, nx, py, ny, pz, nz = faces
        layouts = {
            "row": np.hstack(faces), "column": np.vstack(faces),
            "wide": np.vstack([np.hstack(row) for row in (
                (empty, py, empty, empty), (nx, pz, px, nz), (empty, ny, empty, empty))]),
            "tall": np.vstack([np.hstack(row) for row in (
                (empty, py, empty), (nx, pz, px), (empty, ny, empty), (empty, np.rot90(nz, 2), empty))])}
        # At each native ray sample the Unity direction (x, y, -z).
        expected = directions * [1, 1, -1]
        for name, pixels in layouts.items():
            with self.subTest(layout=name):
                self.image(pixels, textureShape=2, generateCubemap=6, sRGBTexture=0)
                level, _ = self.compile(probe(m_CustomBakedTexture=CUBE, m_Mode=2), name)
                cube = self.cube(level["reflectionProbe"], 3, name)
                np.testing.assert_array_equal(np.rint(cube[..., :3].astype(float)*255), 120 + expected*30)
                np.testing.assert_array_equal(np.rint(cube[..., 3].astype(float)*255),
                                              120 + (expected * [1, 5, 25]).sum(axis=-1))

    def test_prefab_instances_match_table_ids_not_document_order(self):
        prefab = {"fileID": 100100000, "guid": "e" * 32}
        self.asset("Probe.prefab", prefab, documents(probe()))
        self.image(np.full((6, 1, 3), 45, np.uint8), CUBE, textureShape=2, sRGBTexture=0)
        self.image(np.full((6, 1, 3), 205, np.uint8), OTHER, textureShape=2, sRGBTexture=0)
        self.table([OTHER, CUBE], [identity(23, 81), identity(23, 80)])
        earlier = (1001, 80, "PrefabInstance", {"m_SourcePrefab": prefab})
        later = (1001, 81, "PrefabInstance", {"m_SourcePrefab": prefab})
        for i, rows in enumerate(([earlier, later, SETTINGS], [SETTINGS, later, earlier])):
            name = f"instance{i}"
            level, report = self.compile(rows, name)
            self.assertFalse(report["diagnostics"])
            records = {r["probeID"]: r for r in report["environment"] if r["type"] == "ReflectionProbe"}
            self.assertEqual(set(records), {"80-23", "81-23"})
            self.assertEqual(level["reflectionProbe"]["version"], 4)
            field = level["reflectionProbe"]["field"]
            self.assertEqual([p["arrayLayer"] for p in field["probes"]], [0, 1])
            self.assertEqual(field["defaultLayer"], 2)
            self.assertEqual(field["probes"][0]["captureOffset"], [-4, -3, 12])
            self.assertEqual([records[f"{k}-23"]["fieldIndex"] for k in (80, 81)], [0, 1])
            self.assertEqual(self.texture(level["reflectionProbe"], name)[:8], b"AZOA0001")
            if i == 0:
                first = level["reflectionProbe"]
            else:
                self.assertEqual(level["reflectionProbe"], first)
            for key, value in (("80-23", 45), ("81-23", 205)):
                self.assertEqual(records[key]["bakedSource"]["association"], "identity")
                np.testing.assert_allclose(self.cube(records[key]["binding"], 1, name)[..., :3], value/255, atol=.0003)

    def test_only_one_unidentified_baked_pair(self):
        self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2)
        self.table([CUBE])
        level, report = self.compile([SETTINGS, *probe()])
        self.assertEqual(next(r["bakedSource"]["association"] for r in report["environment"]
                              if "bakedSource" in r), "single-baked-probe")
        self.cube(level["reflectionProbe"], 1)
        for i, extra in enumerate((probe(33), probe(33, m_Enabled=0))):
            level, report = self.compile([SETTINGS, *probe(), *extra], f"ambiguous{i}", strict=False)
            self.assertNotIn("reflectionProbe", level)
            self.assertIn("ambiguous-baked-probe-requires-explicit-identities",
                          [d["reason"] for d in report["diagnostics"]])
        self.table([CUBE, OTHER])
        level, report = self.compile([SETTINGS, *probe(), *probe(33)], "many", strict=False)
        self.assertNotIn("reflectionProbe", level)
        self.assertNotIn("Assets/c.png", report["dependencies"])

    def test_direct_texture_wins_conflict_and_can_confirm_unkeyed_row(self):
        image = self.image(np.zeros((1, 2, 3), np.uint8), CUBE)
        self.table([OTHER], [identity(23)])
        level, report = self.compile([*probe(m_BakedTexture=CUBE), SETTINGS], strict=False)
        self.assertEqual(self.texture(level["reflectionProbe"]), image.read_bytes())
        self.assertEqual([d["reason"] for d in report["diagnostics"]], ["baked-probe-conflicts-with-direct-texture"])
        self.table([CUBE, OTHER])
        self.image(np.ones((1, 2, 3), np.uint8), OTHER)
        rows = [*probe(m_BakedTexture=OTHER, m_Enabled=0), *probe(33, m_BakedTexture=CUBE), SETTINGS]
        level, report = self.compile(rows, "matched")
        self.assertEqual(self.texture(level["reflectionProbe"], "matched"), image.read_bytes())
        self.assertEqual(next(r["reflectionProbeTable"]["applied"] for r in report["environment"]
                              if "reflectionProbeTable" in r), 2)

    def test_bad_tables_never_guess_a_target_or_publish_in_strict_mode(self):
        cases = (
            ([CUBE, OTHER], [identity(23), identity(23)], {}, "duplicate-baked-probe-identity"),
            ([CUBE, CUBE], [identity(23), identity(23)], {}, "duplicate-baked-probe-identity"),
            ([CUBE, OTHER], [identity(23)], {}, "baked-probe-table-requires-one-identity-per-cubemap"),
            ([CUBE], [identity(22)], {}, "unresolved-baked-probe-identity"),
            ([CUBE], [identity(23, 70)], {}, "unresolved-baked-probe-identity"),
            ([CUBE], [identity(23)], {"m_Scene": OTHER}, "baked-probe-table-scene-mismatch"),
            ([CUBE], None, {"m_SceneGUID": OTHER["guid"]}, "baked-probe-table-scene-mismatch"),
            ([{"fileID": 0}], [identity(23)], {}, "baked-probe-requires-external-texture-reference"),
        )
        for i, (refs, ids, fields, reason) in enumerate(cases):
            with self.subTest(case=i):
                self.table(refs, ids, **fields)
                level, report = self.compile([SETTINGS, *probe()], f"invalid{i}", strict=False)
                self.assertNotIn("reflectionProbe", level)
                diagnostics = [d for d in report["diagnostics"] if d["reason"] == reason]
                self.assertTrue(diagnostics)
                self.assertEqual(diagnostics[0]["source"], "Assets/Lighting.asset")
                self.assertEqual(diagnostics[0]["fileID"], str(LIGHTING["fileID"]))
                self.assertFalse(any(p.startswith("assets/environment-") for p in report["outputs"]))
        self.table([CUBE, OTHER], [identity(23), identity(23)])
        with self.assertRaisesRegex(ValueError, "duplicate-baked-probe-identity"):
            self.compile([SETTINGS, *probe()], "strict")
        self.assertFalse((self.root / "strict").exists())

    def test_independent_tables_cannot_overwrite_each_other(self):
        local = (1120, 12, "LightingDataAsset", {
            "m_BakedReflectionProbeCubemaps": [CUBE], "m_BakedReflectionProbes": [identity(23)]})
        self.table([OTHER], [{"fileID": 23}])
        for i, rows in enumerate(([local, SETTINGS, *probe()], [SETTINGS, *probe(), local])):
            level, report = self.compile(rows, str(i), strict=False)
            self.assertNotIn("reflectionProbe", level)
            self.assertEqual(sum(d["reason"] == "duplicate-baked-probe-identity"
                                 for d in report["diagnostics"]), 2)

    def test_nonbaked_probes_never_inherit_a_bake(self):
        self.table([CUBE], [identity(23)])
        for mode in (1, 2):
            level, report = self.compile([SETTINGS, *probe(m_Mode=mode)], str(mode), strict=False)
            self.assertNotIn("reflectionProbe", level)
            self.assertIn("baked-probe-target-requires-baked-mode", [d["reason"] for d in report["diagnostics"]])

    def test_invalid_geometry_fails_before_publication(self):
        self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2)
        for fields in ({"m_BoxSize": {"x": 0}}, {"m_BoxSize": {"y": -1}}, {"m_BoxOffset": {"z": "nan"}},
                       {"m_BlendDistance": -1}, {"m_IntensityMultiplier": "1e45"}):
            with self.subTest(fields=fields):
                with self.assertRaisesRegex(ValueError, "Invalid reflection probe"):
                    self.compile(probe(m_BakedTexture=CUBE, **fields), strict=False)
                self.assertFalse((self.root / "out").exists())

    def test_known_layout_and_color_failures_do_not_leave_textures(self):
        cases = (
            ((1, 6), {"textureShape": 1}, "probe-image-requires-cubemap-layout-conversion"),
            ((1, 6), {"generateCubemap": 2}, "probe-image-requires-cubemap-layout-conversion"),
            ((3, 5), {"textureShape": 2}, "probe-cubemap-requires-six-square-faces-in-strip-or-cross"),
            ((1, 2), {"textureShape": 2, "generateCubemap": 5}, "probe-panorama-requires-latlong-or-auto-layout"),
            ((1, 2), {"generateCubemap": 5}, "probe-panorama-requires-latlong-or-auto-layout"),
            ((1, 6), {"sRGBTexture": 3}, "probe-color-space-requires-unambiguous-srgb-or-linear-rgb"),
            ((1, 6), {"sRGBTexture": 1, "mipmaps": {"sRGBTexture": 0}},
             "probe-color-space-requires-unambiguous-srgb-or-linear-rgb"),
            ((1, 8193), {}, "probe-image-exceeds-8192-axis-or-16M-pixels"),
        )
        for i, (shape, meta, reason) in enumerate(cases):
            with self.subTest(case=i):
                self.image(np.zeros((*shape, 3), np.uint8), **meta)
                level, report = self.compile(probe(m_CustomBakedTexture=CUBE), str(i), strict=False)
                self.assertNotIn("reflectionProbe", level)
                self.assertEqual(report["diagnostics"], [{"source": "Assets/Room.unity", "fileID": "23",
                                                         "field": "m_CustomBakedTexture", "reason": reason}])
                self.assertFalse(any(p.startswith("assets/environment-") for p in report["outputs"]))

    def test_icc_and_sixteen_bit_conversions_are_not_silent(self):
        path = self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2)
        Image.new("RGB", (6, 1)).save(path, icc_profile=b"unknown-profile")
        _, report = self.compile(probe(m_BakedTexture=CUBE), "icc", strict=False)
        self.assertIn("probe-color-space", report["diagnostics"][0]["reason"])
        self.image(np.full((1, 6), 4097, np.uint16), textureShape=2)
        _, report = self.compile(probe(m_BakedTexture=CUBE), "depth", strict=False)
        self.assertIn("eight-bit", report["diagnostics"][0]["reason"])

    def test_explicit_wide_gamut_cicp_is_not_treated_as_untagged_srgb(self):
        path = self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2)
        png = path.read_bytes()
        chunk = b"cICP" + bytes([9, 16, 0, 1])
        # Insert after IHDR, before compressed pixels. Pillow may skip this chunk.
        path.write_bytes(png[:33] + struct.pack(">I", 4) + chunk + struct.pack(">I", zlib.crc32(chunk)) + png[33:])
        level, report = self.compile(probe(m_BakedTexture=CUBE), strict=False)
        self.assertNotIn("reflectionProbe", level)
        self.assertIn("probe-color-space", report["diagnostics"][0]["reason"])

    def test_linear_and_srgb_panorama_and_jpeg_strip(self):
        pixels = np.full((1, 2, 4), 127, np.uint8)
        self.image(pixels, sRGBTexture=0)
        level, _ = self.compile(probe(m_BakedTexture=CUBE))
        raw = self.texture(level["reflectionProbe"])
        self.assertEqual(raw[:20], b"AZENV001" + struct.pack("<III", 2, 1, 1))
        np.testing.assert_allclose(np.frombuffer(raw, dtype="<f2", offset=20), 127/255, atol=.0003)
        original = self.image(pixels, sRGBTexture=1)
        level, _ = self.compile(probe(m_BakedTexture=CUBE), "srgb")
        self.assertEqual(self.texture(level["reflectionProbe"], "srgb"), original.read_bytes())
        jpeg = self.asset("strip.jpeg", OTHER, b"", TextureImporter={"textureShape": 2})
        Image.new("RGB", (6, 1), (10, 10, 10)).save(jpeg)
        level, _ = self.compile(probe(m_BakedTexture=OTHER), "jpeg")
        cube = self.cube(level["reflectionProbe"], 1, "jpeg")
        np.testing.assert_allclose(cube[..., :3], (10/255)/12.92, atol=1e-5)

    def test_corrupt_or_missing_input_aborts_transaction(self):
        with self.assertRaisesRegex(ValueError, "Unresolved Unity GUID"):
            self.compile(probe(m_BakedTexture=CUBE), strict=False)
        self.asset("broken.png", CUBE, b"not-a-png")
        with self.assertRaisesRegex(ValueError, "Invalid reflection image"):
            self.compile(probe(m_BakedTexture=CUBE), strict=False)
        self.assertFalse((self.root / "out").exists())

    def test_hdr_and_exr_keep_native_bytes_and_reject_known_nonpanoramas(self):
        def radiance(width):
            header = f"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X {width}\n".encode()
            return header + bytes([128, 64, 32, 131]) * width

        def exr(width):
            # Single uncompressed scanline with a non-zero data-window origin.
            def attr(name, kind, data):
                return name + b"\0" + kind + b"\0" + struct.pack("<I", len(data)) + data

            window = struct.pack("<4i", -2, 7, width-3, 7)
            channels = b"".join(c + b"\0" + struct.pack("<4i", 1, 0, 1, 1) for c in (b"B", b"G", b"R"))
            head = (struct.pack("<II", 20000630, 2) + attr(b"channels", b"chlist", channels + b"\0")
                    + attr(b"compression", b"compression", b"\0") + attr(b"dataWindow", b"box2i", window)
                    + attr(b"displayWindow", b"box2i", window) + attr(b"lineOrder", b"lineOrder", b"\0")
                    + attr(b"pixelAspectRatio", b"float", struct.pack("<f", 1))
                    + attr(b"screenWindowCenter", b"v2f", bytes(8))
                    + attr(b"screenWindowWidth", b"float", struct.pack("<f", 1)) + b"\0")
            return head + struct.pack("<Qii", len(head)+8, 7, width*6) + struct.pack("<e", 4) * (width*3)

        for suffix, ref, encode in (("hdr", CUBE, radiance), ("exr", OTHER, exr)):
            with self.subTest(format=suffix):
                path = self.asset("sky." + suffix, ref, encode(2))
                level, _ = self.compile(probe(m_BakedTexture=ref), suffix)
                self.assertTrue(level["reflectionProbe"]["texture"].endswith("." + suffix))
                self.assertEqual(self.texture(level["reflectionProbe"], suffix), path.read_bytes())
                path.write_bytes(encode(6))
                self.table([ref], [identity(23)])
                level, report = self.compile([SETTINGS, *probe()], "bad-" + suffix, strict=False)
                self.assertNotIn("reflectionProbe", level)
                self.assertEqual(report["diagnostics"][0]["reason"], "probe-hdr-requires-2-to-1-panorama")
                self.assertEqual(report["diagnostics"][0]["field"], "m_BakedReflectionProbeCubemaps[0]")

    def test_duplicate_even_if_one_reference_is_empty(self):
        self.image(np.zeros((1, 6, 3), np.uint8))
        for i, refs in enumerate(([CUBE, {"fileID": 0}], [{"fileID": 0}, CUBE])):
            self.table(refs, [identity(23), identity(23)])
            level, report = self.compile([*probe(), SETTINGS], str(i), strict=False)
            self.assertNotIn("reflectionProbe", level)
            self.assertIn("duplicate-baked-probe-identity", [d["reason"] for d in report["diagnostics"]])

    def test_nested_transform_and_inactive_ancestor(self):
        self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2)
        self.table([CUBE], [dict(SCENE, fileID=23)])
        child = probe()
        child[1][3]["m_Father"] = {"fileID": 42}
        # Unity Y +90 degrees maps (x, y, z) to (z, y, -x); then reflect Z.
        parent = [(1, 41, "GameObject", {"m_Name": "Parent"}),
                  (4, 42, "Transform", {"m_GameObject": {"fileID": 41},
                                         "m_LocalRotation": {"y": 1, "w": 1},
                                         "m_LocalScale": {"x": 1, "y": 1, "z": 1},
                                         "m_LocalPosition": {"x": 5, "y": 0, "z": 7}})]
        level, _ = self.compile([SETTINGS, *child, *parent])
        binding = level["reflectionProbe"]
        np.testing.assert_allclose(binding["capturePosition"], [8, 2, -6])
        np.testing.assert_allclose(binding["center"], [20, 5, -2])
        np.testing.assert_allclose(binding["halfExtents"], [12, 3, 4])
        parent[0][3]["m_IsActive"] = 0
        level, report = self.compile([*parent, *child, SETTINGS], "inactive")
        self.assertNotIn("reflectionProbe", level)
        self.assertEqual(next(r["binding"] for r in report["environment"] if "binding" in r), binding)

    def test_table_confirmation_keeps_direct_probe_precedence(self):
        self.image(np.zeros((1, 6, 3), np.uint8), CUBE, textureShape=2)
        self.image(np.ones((1, 6, 3), np.uint8), OTHER, textureShape=2)
        self.table([CUBE, OTHER], [identity(33), identity(23)])
        level, report = self.compile([*probe(), SETTINGS, *probe(33, m_BakedTexture=CUBE, m_Importance=2)])
        direct = next(r for r in report["environment"] if r.get("probeID") == "33")
        other = next(r for r in report["environment"] if r.get("probeID") == "23")
        self.assertEqual(direct["textureSource"]["source"], "Assets/c.png")
        self.assertEqual(direct["bakedSource"]["field"], "m_BakedReflectionProbeCubemaps[0]")
        self.assertEqual(other["textureSource"]["source"], "Assets/d.png")
        self.assertEqual((direct["fieldIndex"], direct["arrayLayer"]), (0, 0))
        self.assertEqual((other["fieldIndex"], other["arrayLayer"]), (1, 1))
        self.assertEqual(level["reflectionProbe"]["version"], 4)
        field = level["reflectionProbe"]["field"]
        self.assertEqual([item["arrayLayer"] for item in field["probes"]], [0, 1])
        self.assertEqual(field["defaultLayer"], 2)

    def test_external_image_must_address_a_texture_not_a_sprite(self):
        self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2)
        self.table([dict(CUBE, fileID=21300000)], [identity(23)])
        level, report = self.compile([SETTINGS, *probe()], strict=False)
        self.assertNotIn("reflectionProbe", level)
        self.assertEqual(report["diagnostics"][0]["reason"], "probe-texture-requires-matching-image-fileID")
        self.assertEqual(report["diagnostics"][0]["field"], "m_BakedReflectionProbeCubemaps[0]")
        self.assertNotIn("Assets/c.png", report["dependencies"])
        self.image(np.zeros((1, 6, 3), np.uint8), textureShape=2, mainObjectFileID=4321)
        level, _ = self.compile(probe(m_BakedTexture=dict(CUBE, fileID=4321)), "explicit")
        self.cube(level["reflectionProbe"], 1, "explicit")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--work-dir", type=Path)
    WORK = parser.parse_args().work_dir
    unittest.main(argv=[sys.argv[0]], verbosity=2)
