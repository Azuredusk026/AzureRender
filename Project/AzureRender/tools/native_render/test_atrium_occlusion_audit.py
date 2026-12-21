import unittest

import numpy as np

from .atrium_occlusion_audit import COMPUTE_PROGRAMS, EDGES, check_links, combine, reconstruct, stages


class OcclusionAuditTests(unittest.TestCase):
    def test_constant_and_single_texel(self):
        for shape in [(1, 1), (2, 3), (3, 2)]:
            out = reconstruct(np.full(shape, 173, "u1"))
            np.testing.assert_array_equal(out, np.full(tuple(n*2 for n in shape), 173, "u1"))

    def test_diagonals_with_clamped_edges(self):
        data = np.array([[30, 40, 100], [101, 207, 188]], "u1")

        def sample(px, py):
            x, y = (px-.5)/2, (py-.5)/2
            left, top = int(np.floor(x)), int(np.floor(y))

            def fetch(u, v):
                return float(data[min(max(0, v), 1), min(max(0, u), 2)])

            return sum(fetch(u, v)*(1-abs(x-u))*(1-abs(y-v)) for u in [left, left+1]
                       for v in [top, top+1])

        def value(x, y):
            return round((sample(x, y) + sum(sample(x+i, y+j) for i in (-1, 1)
                                             for j in (-1, 1))) / 5)

        expected = [[value(x, y) for x in range(6)] for y in range(4)]
        np.testing.assert_array_equal(reconstruct(data), expected)

    def test_row_direction_and_minimum(self):
        material = np.array([[400 << 10, 800 << 10], [1023 << 10, 0]], "<u4")
        material |= (19 << 20) | 100 | (3 << 30)
        screen = np.array([[40, 250], [160, 255]], "u1")
        visibility, baked, actual = combine(screen, material)
        np.testing.assert_allclose(visibility[0], [160/255, 1])
        np.testing.assert_allclose(baked[1], [400/1023, 800/1023])
        np.testing.assert_allclose(actual, [[160/255, 0], [40/255, 800/1023]])

    def test_invalid_layout(self):
        self.assertRaises(ValueError, reconstruct, np.zeros((2, 3), "f"))
        self.assertRaises(ValueError, reconstruct, np.zeros((0, 6), "u1"))
        self.assertRaises(ValueError, combine, np.zeros((4, 2), "u1"), np.zeros((2, 4), "<u4"))

    def setUp(self):
        self.kernels = {k: dict(resources={}, outputs={}) for k in [*COMPUTE_PROGRAMS, 8912]}
        self.planes = {}
        for src, output, dst, slot, resource in EDGES:
            size = [2560, 1440] if dst == 8912 else [1280, 720]
            fmt = "R16G16B16A16_FLOAT" if resource == 16443 else "R8_UNORM"
            self.kernels[src]["outputs"][str(output)] = [str(resource), fmt, *size, 1]
            self.kernels[dst]["resources"][str(slot)] = [str(resource), fmt, *size, 1]
            for event in [src, dst]:
                self.planes[f"{event}-{resource}"] = ["file", 1, "sample", fmt, *size]
        self.kernels[8912]["resources"]["26"] = ["15855", "R10G10B10A2_UNORM", 2560, 1440, 1]

    def test_resource_reuse_requires_the_same_payload(self):
        check_links(self.kernels, self.planes)
        self.planes["8671-15785"][2] = "previous"
        self.assertRaises(ValueError, check_links, self.kernels, self.planes)

    def test_reject_wrong_mip_and_consumer(self):
        shape = self.kernels[8653]["resources"]["1"]
        shape[-1] = 2
        self.assertRaises(ValueError, check_links, self.kernels, self.planes)
        shape[-1] = 1
        self.kernels[8912]["resources"]["26"][0] = "different"
        self.assertRaises(ValueError, check_links, self.kernels, self.planes)

    def test_unread_dependencies(self):
        self.assertRaises(ValueError, stages, dict(frame=3534, status="passed",
                                                   warnings=[], omitted={"42": ["A"]}))
