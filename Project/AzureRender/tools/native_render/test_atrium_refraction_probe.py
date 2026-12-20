import io
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_refraction_probe import (background, basis_check, convert_uv, corrected_glass, encode, field,
                                      luminance)


def synthetic_shell(path):
    pixels = np.array([[[37, 20, 88, 255], [77, 230, 44, 255]]], dtype=np.uint8)
    blob = bytearray()
    doc = dict(textures=[], images=[], bufferViews=[], materials=[], buffers=[])
    for i in range(5):
        stream = io.BytesIO()
        Image.fromarray(pixels).save(stream, format="PNG")
        payload = stream.getvalue()
        blob.extend(b"\0" * (-len(blob) % 4))
        doc["bufferViews"].append(dict(buffer=0, byteOffset=len(blob), byteLength=len(payload)))
        doc["images"].append(dict(bufferView=i, mimeType="image/png"))
        doc["textures"].append(dict(source=i))
        blob.extend(payload)
    glass = dict(texture=4, contribution=.8, brightness=.45, distortionStrength=.0008,
                 tint=[1, 1, 1, 1], uvTransform=[.7, .7, 0, 0])
    profile = dict(features=["scene-refraction"], sceneRefraction=glass)
    mat = dict(name="M_common_glass+1_001_02", alphaMode="BLEND", doubleSided=True,
               normalTexture=dict(index=1), extras=dict(azureRenderMaterial=profile))
    doc["materials"].append(mat)
    doc["buffers"].append(dict(byteLength=len(blob)))
    path.write_bytes(encode(doc, bytes(blob)))
    constants = np.zeros((32, 4))
    constants[22, :2] = [1., .008]
    constants[23, 1:3] = [.8, .271]
    constants[24] = 1.
    constants[25, :2] = .7
    return constants, pixels


class RefractionProbeTests(unittest.TestCase):
    def test_packed_radiance(self):
        one = (15 << 6) | (15 << 17) | (15 << 27)
        np.testing.assert_allclose(luminance(np.array([0, one, 15 << 27], "<u4")), [0, 1, .0722])

    def test_depth_precedence_and_bilinear(self):
        points = np.array([[2., 1], [2., 2], [2., 3]])
        offsets = np.tile([6., 0], (3, 1))
        depth = np.full((6, 12), 10.)
        depth[2:4, 8] = 2.
        depth[3, 3:5] = 2.
        image = np.indices(depth.shape)[1].astype(float)
        sample, fractions = background(points, offsets, np.full(3, 5.), depth, image)
        np.testing.assert_allclose(sample, [8, 3.5, 2])
        np.testing.assert_allclose(fractions, [1., .25, 0.])
        with self.assertRaises(ValueError):
            background(points, -offsets, np.full(3, 5.), depth, image)

    def test_coordinate_and_vector_conversion_are_independent(self):
        sx, sy, ox, oy = convert_uv([.7, .6, .1, .2])
        for v in np.linspace(0, 1, 7):
            self.assertAlmostEqual((1-v)*sy+oy, 1.-(v*.6+.2))
        self.assertEqual((sx, ox), (.7, .1))
        with self.assertRaises(ValueError):
            convert_uv([0, 1, np.nan, 0])

    def test_culling_distortion_and_normal_are_local(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"source.glb"
            constants, pixels = synthetic_shell(path)
            before = path.read_bytes()
            for refraction, normal in ((False, False), (True, False), (True, True)):
                out = Path(tmp)/"test.glb"
                out.write_bytes(corrected_glass(path, constants, refraction=refraction, normal=normal))
                doc, chunks = read_glb(out)
                self.assertFalse(doc["materials"][0]["doubleSided"])
                profile = doc["materials"][0]["extras"]["azureRenderMaterial"]["sceneRefraction"]
                self.assertEqual(profile["brightness"], .271 if refraction else .45)
                self.assertAlmostEqual(profile["uvTransform"][3], .3 if refraction else 0.)
                binary = chunks[1][1]
                for index in range(5):
                    wanted = pixels.copy()
                    if index == 1 and normal or index == 4 and refraction:
                        wanted[:, :, 1] = 255 - wanted[:, :, 1]
                    np.testing.assert_array_equal(field(doc, binary, index)[0], wanted)
            self.assertEqual(before, path.read_bytes())
            with self.assertRaises(ValueError):
                corrected_glass(path, constants[:4])

    def test_world_tangent_sign_and_projection_guard(self):
        p = np.eye(3)[[0, 1, 2]].copy()
        p[:, 2] = 0
        n = np.tile([0., 0., 1.], (3, 1))
        uv = p[:, :2]
        post = np.zeros((3, 26))
        post[:, 4:6] = uv*[1., -1.] + [0., 1.]
        post[:, 8:11] = n
        post[:, 11:15] = [-1., 0, 0, 1]
        args = p, n, uv, np.array([[0, 1, 2]]), np.eye(4), post
        proof = basis_check(*args, uv, uv)
        self.assertEqual(proof["bitangent"]["maximum"], -1.)
        self.assertEqual(proof["tangent"]["minimum"], 1.)
        with self.assertRaises(ValueError):
            basis_check(*args, uv, uv+.2)


if __name__ == "__main__":
    unittest.main()
