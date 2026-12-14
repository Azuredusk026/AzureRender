import unittest

import numpy as np

from native_render.atrium_effect_probe import (
    classify_albedo, decode_streams, layer_uv, projected_effect,
)


class EffectTests(unittest.TestCase):
    def test_streams_skip_packed_normal_and_validate_indices(self):
        vertices = np.array([[0, 0, 0, np.nan], [1, 0, 0, 0], [0, 1, 0, 0]], "<f4")
        uv = np.arange(6, dtype="<f4").reshape(3, 2)
        colors = bytes([255, 0, 128, 51])*3
        raw = vertices.tobytes() + uv.tobytes() + colors
        xyz, coords, rgba, indices = decode_streams(raw + bytes([1, 0, 2, 0, 0, 0]), 3, 3)
        np.testing.assert_array_equal(xyz, vertices[:, :3])
        np.testing.assert_array_equal(coords, uv)
        np.testing.assert_array_equal(indices, [1, 2, 0])
        np.testing.assert_allclose(rgba[1], [1., 0., 128/255, .2])
        for bad in (raw, raw + bytes([3, 0, 2, 0, 0, 0])):
            with self.assertRaises(ValueError):
                decode_streams(bad, 3, 3)

    def test_clock_and_rotation_precede_scale_offset(self):
        layer = dict(speed=[.5, 0], rotation=[0, -1, 1, 0], scaleOffset=[2, 1, -.5, 0])
        np.testing.assert_allclose(layer_uv([[.5, .5]], layer, 1), [[.5, 0]])
        with self.assertRaises(ValueError):
            layer_uv([[0, np.nan]], layer, 1)

    def test_camera_relative_transform_and_jitter(self):
        transform = np.eye(4)[:, :3]
        transform[3] = [1, 0, 0]
        args = (transform, [1, 0, 0], np.eye(4), [-.1, .2], .25)
        world, clip = projected_effect([[0, 0, 2]], *args)
        np.testing.assert_allclose(world, [[1, 0, 2]])
        np.testing.assert_allclose(clip, [[-.1, .2, 1.75, 1]])
        with self.assertRaises(ValueError):
            projected_effect([[0, 0, 0]], *args)

    def test_large_view_error_does_not_imply_wrong_texture(self):
        native = np.zeros((3, 3), np.uint8)
        view = np.array([[100]*3, [0]*3, [100]*3], np.uint8)
        texture = np.array([[3]*3, [0]*3, [95]*3], np.uint8)
        stats = classify_albedo(native, view, texture)
        self.assertEqual((stats["samples"], stats["largeViewError"], stats["textureAgrees"]), (3, 2, 1))
        with self.assertRaises(ValueError):
            classify_albedo(native, view[:1], texture)
