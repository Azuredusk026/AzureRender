"""Independent sail and split-seam fixtures for pose-space cloth constraints."""

import json
from pathlib import Path
import tempfile
import unittest
from types import SimpleNamespace

import numpy as np

from tools.npr_room.garment_orientation import (
    contact_envelope, neighborhood, orientation, posed_normal_delta, predict, relax, signed_area,
    transport_edges,
)
from tools.npr_room.room_seat_contact import Skin, add_values
from tools.npr_room.room_sleeve import bake, fit, measure_contact, panel_mobility, sleeve_mask
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.npr_room.verify_room_sleeve import normal_disagreements, self_crossings, visible_length


class AreaTests(unittest.TestCase):
    def setUp(self):
        self.rest = np.array([[0., 0., 0.], [.04, 0., 0.], [.02, .03, 0.], [.02, .03, 0.]])
        self.maps = np.tile(np.eye(3), (4, 1, 1))
        self.faces = np.array([[0, 1, 2]])
        self.free = np.array([False, False, True, True])

    def test_projected_contact_clips_to_frame_and_unions_foreground_occluders(self):
        segment = [[0., 1., 2.], [10., 1., 2.]]
        bounds = [1., 0., 9., 2.]
        # At y = 1 the blockers cover [2, 6] and [4, 8].
        blocker = np.array([[2., 0., 1.], [10., 0., 1.], [2., 2., 1.]])
        mesh = np.stack((blocker, blocker+[2., 0., 0.], blocker))
        self.assertAlmostEqual(visible_length(segment, mesh, bounds), 2.)
        self.assertAlmostEqual(visible_length(segment[::-1], mesh, bounds), 2.)
        self.assertAlmostEqual(visible_length(segment, mesh+[0., 0., 1.], bounds), 8.)
        self.assertAlmostEqual(visible_length(segment, mesh[:0], bounds), 8.)
        self.assertEqual(visible_length(segment, mesh, [1., 2., 9., 3.]), 0.)
        with self.assertRaisesRegex(ValueError, "positive-depth"):
            visible_length(segment, mesh-[0., 0., 1.], bounds)

    def test_subpixel_contact_uses_perspective_depth(self):
        # 1/z varies from 1 to .25. A front plane at z=2 hides the final third.
        segment = [[0., 0., 1.], [.3, 0., 4.]]
        plane = [[[-1., -1., 2.], [1., -1., 2.], [0., 2., 2.]]]
        self.assertAlmostEqual(visible_length(segment, plane, [-1., -1., 1., 1.]), .2)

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

    def test_contact_fades_in_seconds_and_releases_between_hits(self):
        times = [0., .05, .1, .15, .2, .35, .5, .6, .7]
        hits = np.array([False, False, False, True, False, False, False, True, False])
        np.testing.assert_allclose(contact_envelope(times, hits, .05, .1),
                                   [0., .5, 1., 1., 1., 0., .5, 1., .5], atol=1.e-12)
        np.testing.assert_array_equal(contact_envelope(times, hits & False, 0., .1), 0.)
        for invalid in (times[::-1], times[:-1], [np.nan]*len(times)):
            with self.assertRaisesRegex(ValueError, "contact samples"):
                contact_envelope(invalid, hits, 0., .1)
        with self.assertRaises(ValueError):
            contact_envelope(times, hits, 0., 0.)

    def test_stiffness_recovers_compression_without_rescaling_the_model(self):
        graph = neighborhood(self.rest, .08)
        for scale in (.5, 2.):
            maps = self.maps * [scale, scale*.5, -scale]
            posed = self.rest * [scale, scale*.5, -scale] + [1., 2., 3.]
            change = transport_edges(self.rest, posed, maps, self.free, graph,
                                     np.zeros_like(posed), 1., 0.)
            np.testing.assert_array_equal(change[:2], 0.)
            np.testing.assert_array_equal(change[2], change[3])
            self.assertTrue(.013*scale < change[2, 1] <= .015*scale)
        with self.assertRaises(ValueError):
            transport_edges(self.rest, posed, maps, self.free, graph, change, 1.1, .5)

    def test_gradient_limits_edge_prediction_at_a_weak_panel_attachment(self):
        graph = neighborhood(self.rest, .08)
        posed = self.rest.copy()
        posed[2:, 1] -= .01
        args = (self.rest, posed, self.maps, self.free, graph, np.zeros_like(posed), .75, .38)
        full = transport_edges(*args)
        np.testing.assert_array_equal(transport_edges(*args, mobility=np.ones(4)), full)
        influence = np.array([1., .25, .01, .01])
        gain = panel_mobility(influence, .25)
        np.testing.assert_allclose(gain, [1., 1., .04, .04])
        limited = transport_edges(*args, mobility=gain)
        self.assertTrue(0 < limited[2, 1] < full[2, 1])
        np.testing.assert_array_equal(limited[2], limited[3])
        np.testing.assert_array_equal(limited[:2], 0.)
        for invalid in (0., 1.2, np.nan, True):
            with self.assertRaisesRegex(ValueError, "mobility"):
                panel_mobility(influence, invalid)
        for invalid in (gain[:2], -gain, gain*np.nan):
            with self.assertRaisesRegex(ValueError, "mobility"):
                transport_edges(*args, mobility=invalid)

    def test_pose_normals_follow_bend_with_opposite_lining_and_mirrored_scale(self):
        # Both layers share positions but use distinct indices with opposite winding.
        bent = self.rest[:3].copy()
        bent[2, 2] += .03
        points = np.vstack((bent, bent))
        faces = np.array([[0, 1, 2], [5, 4, 3]])
        movable = np.ones(6, dtype=bool)
        movable[0] = False
        original = np.tile([0., 0., 1.], (6, 1))
        original[3:] *= -1
        for sign in (1, -1):
            maps = np.tile(np.diag([sign, .6, 1.]), (6, 1, 1))
            delta = posed_normal_delta(points*[sign, 1., 1.], faces, maps, movable, original)
            np.testing.assert_array_equal(delta[0], 0.)
            rendered = np.einsum("ijk,ik->ij", maps, original+delta)
            rendered /= np.linalg.norm(rendered, axis=1)[:, None]
            np.testing.assert_allclose(rendered[1], np.array([0., -1., 1.])/np.sqrt(2))
            np.testing.assert_allclose(rendered[1], -rendered[4])
            mirrored = points*[sign, 1., 1.]
            self.assertEqual(normal_disagreements(mirrored, faces, maps, original+delta), 0)
            self.assertEqual(normal_disagreements(mirrored, faces, maps, -original-delta), 2)
            with self.assertRaisesRegex(ValueError, "normal"):
                normal_disagreements(mirrored, faces, maps, original*0)
        maps[1, 1, 1] = 0.
        with self.assertRaisesRegex(ValueError, "singular"):
            posed_normal_delta(points, faces, maps, movable, original)

    def test_support_trace_matches_source_and_distinguishes_panels(self):
        points = np.vstack((self.rest[:3], self.rest[:3]+[.1, 0., 0.]))
        sail = SimpleNamespace(joints=[0, 1], slots=np.array([[0], [1]]), weights=np.ones((2, 1)),
                               triangles=np.arange(6).reshape(2, 3), parents=[-1, 0],
                               tracks=lambda _: (), vertices=lambda world, base: points+base,
                               local_pose=lambda _, t: [([0.]*3, [0., 0., 0., 1.], [1.]*3)]*2)
        support = np.array([[[.02, .01, -.01], [.02, .01, .01], [.03, .01, .01]]])
        settings = dict(garment="sail", support="rail", supportJoint=0, holdSeconds=0., fadeSeconds=.04)

        def joint(index, offset):
            transform = np.eye(4)
            transform[0, 3] = offset
            return dict(index=index, world=transform.T.ravel().tolist())

        rows = [dict(frame=i, nodes=dict(
            sail=dict(animation=dict(clip=1, seconds=i*.1), joints=[joint(0, 1.), joint(1, 1.)]),
            rail=dict(joints=[joint(0, shift)]))) for i, shift in enumerate((1., 1.1), 1)]
        panels = [points[:, 0] < .1, points[:, 0] >= .1]
        with tempfile.TemporaryDirectory() as folder:
            trace = Path(folder)/"frames.jsonl"

            def evaluate(samples):
                trace.write_text("".join(json.dumps(row)+"\n" for row in samples), encoding="utf8")
                return measure_contact(sail, 1, np.array([0., .1, .2]), np.zeros_like(points),
                                       panels, trace, support, settings)

            np.testing.assert_array_equal(evaluate(rows), [[0., 0.], [1., 0.], [0., 1.]])
            with self.assertRaisesRegex(ValueError, "Incomplete"):
                evaluate(rows[:1])
            with self.assertRaisesRegex(ValueError, "Discontinuous"):
                evaluate(rows[::-1])
            rows[-1]["nodes"]["sail"]["joints"][1] = joint(1, .99)
            with self.assertRaisesRegex(ValueError, "pose mismatch"):
                evaluate(rows)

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
