import unittest

from native_render.atrium_glass_shell import interface_pairs


class InterfaceTests(unittest.TestCase):
    def test_pair_needs_distinct_depth_and_opposing_winding(self):
        a = [[-2, -1, 1], [2, -1, 1], [0, 2, 1]]
        b = [[x, y, 1.04] for x, y, z in a]
        self.assertEqual(interface_pairs([a, b], [0, 0, 0])["paired"], 0)
        self.assertEqual(interface_pairs([a, a[::-1]], [0, 0, 0])["paired"], 0)
        hits = interface_pairs([a, b[::-1]], [0, 0, 0])
        self.assertEqual(hits["paired"], 2)
        self.assertEqual(hits["weightedFraction"], 1)
        self.assertAlmostEqual(hits["medianPathM"], .04)
        self.assertEqual(interface_pairs([a, b[::-1]], [0, 0, 0], .03)["paired"], 0)

    def test_reject_invalid_mesh(self):
        for mesh in ([], [[[0., 0., 0.]] * 3], [[[0., float("nan"), 0.]] * 3]):
            with self.assertRaises(ValueError):
                interface_pairs(mesh, [0, 0, 0])

    def test_single_interface_preserves_optics_and_input(self):
        from native_render.atrium_glass_shell import single_interface
        glass = dict(schemaVersion=2, features=["scene-refraction"],
                     sceneRefraction=dict(brightness=.45, distortionStrength=.0008))
        m = dict(alphaMode="BLEND", doubleSided=True, extras=dict(azureRenderMaterial=glass))
        doc = dict(materials=[m], meshes=[dict(name="panel")])
        result = single_interface(doc)
        self.assertTrue(m["doubleSided"])
        self.assertEqual(result, dict(doc, materials=[dict(m, doubleSided=False)]))
        for other in (dict(materials=[]), dict(materials=[m, m]), result,
                      dict(materials=[dict(m, alphaMode="OPAQUE")]), dict(materials=[dict(m, extras={})])):
            with self.assertRaises(ValueError):
                single_interface(other)

    def test_transform_maps_identical_texels_after_flipping_both_inputs(self):
        from native_render.atrium_glass_shell import flipped_v_transform
        for source in ([.7, .7, 0., 0.], [1., 1., 0., 0.], [2., -.5, .25, -.7]):
            u, v, x, y = flipped_v_transform(source)
            self.assertEqual([u, v, x], source[:3])
            for t in (-1., .2, 1., 2.3):
                self.assertAlmostEqual(v * (1. - t) + y, 1. - (v * t + source[3]))
            for a, b in zip(flipped_v_transform([u, v, x, y]), source):
                self.assertAlmostEqual(a, b)
        self.assertAlmostEqual(flipped_v_transform([.7, .7, 0., 0.])[3], .3)

    def test_transform_requires_finite_four_component_input(self):
        from native_render.atrium_glass_shell import flipped_v_transform
        for bad in ([], [1, 1, 0], [[1, 1, 0, 0]], [1, 1, 0, float("nan")], [1, 1, 0, float("inf")]):
            with self.assertRaises(ValueError):
                flipped_v_transform(bad)

    def test_uv_binding_preserves_primitive_multiplicity_across_seams(self):
        from native_render.atrium_glass_shell import uv_triangle_counts
        uv = [[0, 0], [1, 0], [0, 1], [0, 0], [1, 1]]
        first = uv_triangle_counts(uv, [0, 1, 2, 1, 2, 4])
        self.assertEqual(first, uv_triangle_counts(uv, [4, 1, 2, 2, 1, 3]))
        self.assertNotEqual(first, uv_triangle_counts(uv, [0, 1, 2, 2, 1, 3]))
        self.assertNotEqual(first, uv_triangle_counts(uv, [0, 1, 2, 1, 2, 4, 3, 1, 2]))

    def test_uv_binding_rejects_invalid_indices_and_coordinates(self):
        from native_render.atrium_glass_shell import uv_triangle_counts
        for indices in ([], [0], [0, 0, 1], [-1, 0, 0], [0., 0., 0.], [[0, 0, 0]]):
            with self.assertRaises(ValueError):
                uv_triangle_counts([[1, 1]], indices)
        for uv in ([], [[0]], [[1, float("inf")]]):
            with self.assertRaises(ValueError):
                uv_triangle_counts(uv, [0, 0, 0])
