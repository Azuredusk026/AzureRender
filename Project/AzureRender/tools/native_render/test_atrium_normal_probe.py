import hashlib
import io
import json
import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

from native_render.atrium_normal_probe import assemble, compare_axes, convert, decode_world, frame, visible_samples
from native_render.atrium_sign_probe import _json


class NormalProbeTests(unittest.TestCase):
    def test_perspective_sampling_and_occlusion(self):
        # The three screen-space corners are (0,0), (4,0), (0,4).
        p = [[0, 0, 1], [8, 0, 2], [0, -4, 1]]
        a = [[0], [1], [0]]
        mask = np.zeros((5, 5), dtype=bool)
        mask[1, 1] = mask[2, 1] = True
        depth = np.ones(mask.shape)
        depth[1, 1] = 8 / 7
        args = (p, a, [[0, 1, 2]], mask, depth, 1, [.5, .5], .1, .01)
        np.testing.assert_allclose(visible_samples(*args), [[1, 1, 1 / 7]])
        depth[1, 1] = .5
        self.assertEqual(visible_samples(*args).shape, (0, 3))
        with self.assertRaises(ValueError):
            visible_samples(*args[:3], mask[:-1], *args[4:])

    def test_packed_axes_with_fold_and_ignored_upper_bits(self):
        values = np.array([512 | (512 << 10), 1023 | (512 << 10),
                           512 | (1023 << 10), 0], dtype="<u4")
        actual = decode_world(values)
        np.testing.assert_allclose(actual, [[0, 1, 0], [-1, 0, 0], [0, 0, 1], [0, -1, 0]],
                                   atol=.002)
        np.testing.assert_array_equal(actual, decode_world(values | np.uint32(0xfff00000)))
        with self.assertRaises(ValueError):
            decode_world(values.astype(float))

    def test_mirrored_uv_and_mirrored_model(self):
        p = np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0]])
        n = np.tile([0, 0, 1], (3, 1))
        for sign in (1, -1):
            uv = p[:, :2] * [1, sign]
            t, w = frame(p, n, uv, [[0, 1, 2]])
            np.testing.assert_allclose(t, np.tile([1, 0, 0], (3, 1)))
            np.testing.assert_array_equal(w, sign)
            mirror = np.diag([-1, 1, 1])
            b = np.cross(n @ mirror, t @ mirror) * (w[:, None] * np.linalg.det(mirror))
            np.testing.assert_array_equal(b, np.tile([0, sign, 0], (3, 1)))

    def test_reject_invalid_triangles_and_exclude_singular_chart(self):
        p = np.eye(3)
        uv = np.zeros((3, 2))
        t, _ = frame(p, p, uv, [[0, 1, 2]])
        self.assertFalse(t.any())
        for faces in ([[0, 1, -1]], [[0, 1, 3]], [[0, 1]], [[0., 1., 2.]]):
            with self.assertRaises(ValueError):
                frame(p, p, uv, faces)

    def test_separate_red_green_and_joint_signs(self):
        obs = np.array([[1., 2., 3.], [-2., -1., 3.]])
        scores = compare_axes(obs, obs * [1, -1, 1])
        self.assertLess(scores["xY"]["mean"], 1.e-5)
        self.assertGreater(min(scores[k]["mean"] for k in ("xy", "Xy", "XY")), 1)
        for bad in (np.zeros_like(obs), obs[:1], obs * np.nan):
            with self.assertRaises(ValueError):
                compare_axes(obs, bad)

    @staticmethod
    def fixture(shared=False, extensions=None):
        buf = io.BytesIO()
        pixels = np.array([[[1, 2, 3, 4], [5, 255, 6, 7]]], dtype=np.uint8)
        Image.fromarray(pixels).save(buf, format="PNG")
        data = buf.getvalue()
        mat = dict(name="test", normalTexture=dict(index=0))
        if shared:
            mat["emissiveTexture"] = dict(index=0)
        if extensions is not None:
            mat["extensions"] = extensions
        doc = dict(materials=[mat], textures=[dict(source=0)],
                   images=[dict(bufferView=0, mimeType="image/png")],
                   bufferViews=[dict(buffer=0, byteLength=len(data))],
                   buffers=[dict(byteLength=len(data))])
        body = json.dumps(doc).encode()
        body += b" " * (-len(body) % 4)
        binary = data + b"\0" * (-len(data) % 4)
        header = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(body) + len(binary), len(body), b"JSON")
        raw = header + body + struct.pack("<I4s", len(binary), b"BIN\0") + binary
        return raw, hashlib.sha256(data).hexdigest(), binary

    def test_multi_binding_receipt_and_legacy_receipt(self):
        raw, texture, _ = self.fixture()
        output = convert(raw, "test", texture)
        source = hashlib.sha256(raw).hexdigest()
        updated = hashlib.sha256(output).hexdigest()
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "project").mkdir()
            keys = ["project/a.glb", "project/b.glb"]
            binding = dict(material="test", texture=texture)
            for key in keys:
                (root / key).write_bytes(raw)
            before = _json(dict.fromkeys(keys, source))
            after = _json(dict.fromkeys(keys, updated))
            (root / "staged.json").write_bytes(before)
            proof = dict(manifest=hashlib.sha256(before).hexdigest(), finalManifest=hashlib.sha256(after).hexdigest(),
                         assets=[dict(path=k, source=source, output=updated) for k in keys])
            legacy = assemble(root, {**proof, **binding})
            for entry in proof["assets"]:
                entry.update(binding)
            self.assertEqual(assemble(root, proof), legacy)
            self.assertEqual(legacy["staged.json"], after)
            self.assertEqual((root / keys[0]).read_bytes(), raw)
            with self.assertRaises(ValueError):
                assemble(root, {**proof, **binding, "material": "different"})
            proof["assets"][-1]["path"] = keys[0]
            with self.assertRaises(ValueError):
                assemble(root, proof)

    def test_only_normal_green_changes(self):
        raw, digest, binary = self.fixture()
        changed = convert(raw, "test", digest)
        end = 20 + struct.unpack_from("<I", changed, 12)[0]
        doc = json.loads(changed[20:end])
        self.assertEqual(changed[end + 8:end + 8 + len(binary)], binary)
        view = doc["bufferViews"][doc["images"][0]["bufferView"]]
        start = end + 8 + view["byteOffset"]
        with Image.open(io.BytesIO(changed[start:start + view["byteLength"]])) as image:
            np.testing.assert_array_equal(np.asarray(image), [[[1, 253, 3, 4], [5, 0, 6, 7]]])

    def test_scalar_emissive_strength_is_preserved(self):
        ext = {"KHR_materials_emissive_strength": {"emissiveStrength": 4.25}}
        raw, digest, _ = self.fixture(extensions=ext)
        output = convert(raw, "test", digest)
        length = struct.unpack_from("<I", output, 12)[0]
        self.assertEqual(json.loads(output[20:20 + length])["materials"][0]["extensions"], ext)
        for invalid in ({"unknown": {}}, {"KHR_materials_emissive_strength": {"index": 0}},
                        {"KHR_materials_emissive_strength": []}, {"KHR_materials_emissive_strength": 1},
                        {"KHR_materials_emissive_strength": {"emissiveStrength": -1}}):
            raw, digest, _ = self.fixture(extensions=invalid)
            with self.assertRaises(ValueError):
                convert(raw, "test", digest)

    def test_material_digest_and_sharing_guards(self):
        raw, digest, _ = self.fixture()
        for args in ((raw, "bad", digest), (raw, "test", "0" * 64),
                     (self.fixture(True)[0], "test", digest), (raw[:-1], "test", digest)):
            with self.assertRaises(ValueError):
                convert(*args)
