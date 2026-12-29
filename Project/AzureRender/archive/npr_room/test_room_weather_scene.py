"""Source radiance and particle coverage contracts for selectable room weather."""
import io
import unittest

import numpy as np

from tools.npr_room.room_weather_scene import camera_sample_mask, encode_material_radiance, read_radiance, sky_mesh
from tools.npr_room.windows_sky_environment import rgbe, write_hdr


class RoomWeatherSceneTest(unittest.TestCase):
    def test_hdr_rle_and_material_scale_preserve_high_values(self):
        rgb = np.tile(np.asarray([0.0, .32, 3.25]), (3, 8, 1))
        stream = io.BytesIO()
        write_hdr(stream, rgbe(rgb))
        stream.seek(0)
        decoded = read_radiance(stream)
        material, scale, uncertainty = encode_material_radiance(decoded)
        self.assertGreater(scale, 1)
        self.assertGreater(material[..., 1].min(), 30)
        self.assertLess(uncertainty, .030)
        np.testing.assert_allclose(decoded, rgb, atol=.017)

    def test_sky_uv_matches_equirectangular_source(self):
        position, uv, indices = sky_mesh(8, 4, 50)
        center_row = 2 * 9
        np.testing.assert_allclose(position[center_row + 4], [50, 0, 0], atol=1e-6)
        np.testing.assert_allclose(uv[center_row + 4], [.5, .5])
        self.assertEqual(indices.size, 8 * 4 * 6)

    def test_frustum_filters_outside_positive_opacity_samples(self):
        camera = {"position": [0,0,0], "target": [0,0,-1], "up": [0,1,0],
                  "fieldOfViewDegrees": 40, "nearPlane": .1, "farPlane": 20, "aspect": 1.0}
        points = [[0,0,1], [1,0,1], [0,0,-1], [0,0,30], [0,0,2]]
        selected = camera_sample_mask(points, [64,255,255,255,0], camera)
        np.testing.assert_array_equal(selected, [True,False,False,False,False])
        camera["target"] = [1,0,0]
        selected = camera_sample_mask([[2,0,0],[0,0,2]], [5,255], camera)
        np.testing.assert_array_equal(selected, [True,False])
