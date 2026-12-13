"""Independent sail and split-seam fixtures for pose-space cloth constraints."""

import unittest
from types import SimpleNamespace

import numpy as np

from tools.npr_room.garment_orientation import neighborhood, orientation, predict, relax, signed_area
from tools.npr_room.room_seat_contact import Skin, add_values
from tools.npr_room.room_sleeve import bake, fit, sleeve_mask
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.npr_room.verify_room_sleeve import self_crossings


class AreaTests(unittest.TestCase):
    def setUp(self):
        self.rest = np.array([[0., 0., 0.], [.04, 0., 0.], [.02, .03, 0.], [.02, .03, 0.]])
        self.maps = np.tile(np.eye(3), (4, 1, 1))
        self.faces = np.array([[0, 1, 2]])
        self.free = np.array([False, False, True, True])

    def test_folded_seam_is_welded_and_pins_are_fixed(self):
        posed = self.rest.copy()
        posed[2:, 1] = -.01
        offset = relax(self.rest, posed, self.maps, self.faces, self.free)
        np.testing.assert_array_equal(offset[:2], 0)
        np.testing.assert_array_equal(offset[2], offset[3])
        normal, area = orientation(self.rest, self.faces, self.maps)
        self.assertGreater(signed_area(posed+offset, self.faces, normal)[0], .249 * area[0])
        posed[3, 2] = .005
        separate = relax(self.rest, posed, self.maps, self.faces, self.free)
        np.testing.assert_array_equal(separate[3], 0)

    def test_rotation_translation_and_mirror_preserve_shape(self):
        graph = neighborhood(self.rest, .08)
        for sign in (1., -1.):
            rotation = np.array([[0., 0., sign], [0., 1., 0.], [-1., 0., 0.]])
            maps = self.maps @ rotation
            posed = self.rest @ rotation.T + [1., 2., -3.]
            np.testing.assert_allclose(predict(self.rest, posed, maps, self.free, graph), 0., atol=1.e-12)
            np.testing.assert_array_equal(relax(self.rest, posed, maps, self.faces, self.free), 0.)

    def test_crossing_is_independent_of_orientation(self):
        points = np.array([[0., 0., 0.], [.04, 0., 0.], [.02, .03, 0.],
                           [.02, .01, -.01], [.02, .01, .01], [.03, .01, .01]])
        faces = np.arange(6).reshape(2, 3)
        self.assertEqual(self_crossings(points, faces, np.arange(6)), 1)
        self.assertEqual(self_crossings(points, faces, np.array([0, 1, 2, 2, 4, 5])), 0)
        points[3:, 2] += .04
        self.assertEqual(self_crossings(points, faces, np.arange(6)), 0)

    def test_nonfinite_points_and_invalid_indices(self):
        with self.assertRaises(ValueError):
            neighborhood(self.rest, -1.)
        with self.assertRaises(ValueError):
            relax(self.rest, self.rest, self.maps, np.array([[4, 0, 1]]), self.free)
        with self.assertRaises(ValueError):
            relax(self.rest, self.rest*np.nan, self.maps, self.faces, self.free)
        with self.assertRaises(ValueError):
            relax(self.rest, self.rest, self.maps, self.faces, self.free, fraction=0)

    def test_intermediate_fold_is_selected_from_the_source_track(self):
        # A triangular sail pinned on the lower edge. The tip crosses it at sample 1.
        def transforms(world):
            maps = np.tile(np.eye(4), (4, 1, 1))
            maps[2:, 1, 3] = world[0][1, 3]
            return maps

        sail = SimpleNamespace(
            position=np.column_stack((self.rest, np.ones(4))), triangles=self.faces,
            primitive={"attributes": {"NORMAL": 0}}, parents=[-1], tracks=lambda _: (),
            local_pose=lambda _, t: [([0., -.04 if t == .35 else 0., 0.], [0., 0., 0., 1.], [1.]*3)],
            vertex_maps=transforms, rows=lambda *_: np.tile([0., 0., 1.], (4, 1)))
        args = (np.zeros((3, 1)), np.zeros((1, 4, 3)), self.free, neighborhood(self.rest, .01))
        shapes = fit(sail, 0, np.array([0., .35, .9]), *args)
        self.assertEqual(list(shapes), [0, 1, 2])
        self.assertGreater(shapes[1][0][2, 1], .01)
        np.testing.assert_array_equal(shapes[1][0][2], shapes[1][0][3])
        np.testing.assert_array_equal(shapes[0][0], 0.)
        with self.assertRaisesRegex(ValueError, "increasing"):
            fit(sail, 0, np.array([0., .35, .35]), *args)

    def test_reject_unrecognized_weights_and_configuration(self):
        mesh = SimpleNamespace(doc={"nodes": [{"name": "mast"}]}, joints=[0],
                               slots=np.zeros((1, 4), dtype=int), weights=np.array([[1., 0., 0., 0.]]),
                               primitive={"attributes": {}})
        self.assertTrue(sleeve_mask(mesh, ["mast"])[0])
        with self.assertRaisesRegex(ValueError, "skeleton"):
            sleeve_mask(mesh, ["other"])
        mesh.weights[0, 0] = .7
        with self.assertRaisesRegex(ValueError, "normalized"):
            sleeve_mask(mesh, ["mast"])
        mesh.weights[0, 0] = 1.
        mesh.primitive["attributes"]["WEIGHTS_1"] = 1
        with self.assertRaisesRegex(ValueError, "four influences"):
            sleeve_mask(mesh, ["mast"])
        with self.assertRaisesRegex(ValueError, "configuration"):
            bake(mesh, {"schemaVersion": 2})

    def test_animated_sail_preserves_unselected_clip_and_original_track(self):
        raw = bytearray()
        doc = dict(buffers=[{}], bufferViews=[], accessors=[], animations=[],
                   nodes=[dict(name="mast"), dict(name="tip"), dict(mesh=0, skin=0)])

        def add(values, kind):
            return add_values(doc, raw, values, kind)

        attrs = dict(POSITION=add(self.rest, "VEC3"), NORMAL=add([[0., 0., 1.]]*4, "VEC3"),
                     WEIGHTS_0=add([[1., 0., 0., 0.]]*4, "VEC4"),
                     JOINTS_0=add_accessor(doc, raw, bytes(8)+bytes([1, 0, 0, 0])*2, 4, "VEC4", 5121))
        prim = dict(attributes=attrs, indices=add_accessor(doc, raw, bytes(range(3)), 3, "SCALAR", 5121),
                    targets=[dict(POSITION=add(np.zeros((4, 3)), "VEC3"))])
        doc["meshes"] = [dict(primitives=[prim], weights=[0.], extras=dict(targetNames=["tension"]))]
        doc["skins"] = [dict(joints=[0, 1], inverseBindMatrices=add([np.eye(4)]*2, "MAT4"))]
        times = add([0., .35, .9], "SCALAR")
        for name in ("bend", "unrelated"):
            doc["animations"].append(dict(name=name, channels=[
                dict(target=dict(node=1, path="translation"), sampler=0),
                dict(target=dict(node=2, path="weights"), sampler=1)], samplers=[
                    dict(input=times, output=add([[0., 0., 0.], [0., -.04, 0.], [0., 0., 0.]], "VEC3")),
                    dict(input=times, output=add([0., .5, 1.], "SCALAR"))]))
        settings = dict(schemaVersion=1, clips=["bend"], bones=["tip"], neighborhoodMeters=.01)
        binary = bake(Skin(doc, bytes(raw)), settings)
        fitted = Skin(doc, bytes(binary))
        self.assertEqual(len(fitted.mesh["weights"]), 4)
        for animation in doc["animations"]:
            sampler = animation["samplers"][1]
            track = fitted.rows(sampler["output"], 1).reshape(3, 4)
            np.testing.assert_array_equal(track[:, 0], [0., .5, 1.])
            expected = np.eye(3) if animation["name"] == "bend" else np.zeros((3, 3))
            np.testing.assert_array_equal(track[:, 1:], expected)
        with self.assertRaisesRegex(ValueError, "before sleeve"):
            bake(fitted, settings)
