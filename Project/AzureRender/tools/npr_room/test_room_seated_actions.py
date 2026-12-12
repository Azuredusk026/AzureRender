"""Check staged Room action bindings, drape selection and spatial contact queries."""

import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

import numpy as np

from tools.npr_room.room_jacket_drape import drape_pose, fill_reading_hold, hem_weights
from tools.npr_room.room_seat_contact import crossing_faces
from tools.npr_room.room_seated_actions import BEGIN, CONFIG, bind_script, compile_routes, install
from tools.npr_room.verify_room_seated_actions import TriangleGrid, check_interruptions, prop_timing


TIMER = """local story_face_tracks = {"expression-v1-fnv64:0123456789abcdef"}
local function announceTimer()
    settings = loadSettings()
    if roomOpening and not birthdaySpeaking then return end
    if roomToolbar then roomToolbar:update(not not speaking) end
            applied = applied or batch.dispatch(event)
end
"""


def project(room):
    assets = room / "assets"
    heroine = assets / "heroine"
    heroine.mkdir(parents=True)
    clips = [clip for row in CONFIG["actions"] for clip in row["clips"]] + ["anim_wild_window_close_0"]
    body = {"animations": [{"name": clip, "samplers": [{"input": 0}, {"input": 1}]} for clip in clips],
            "accessors": [{"max": [.25]}, {"max": [2.5]}]}
    graph = {"states": [{"name": f"state-{i}", "clip": i} for i in range(len(clips))],
             "eventTracks": [{"clip": 0, "events": [
                 {"seconds": 0, "name": "PlayChairAnimationOpenWindow"},
                 {"seconds": .2, "name": "PlayChairAnimationCloseWindow"}]}]}
    chair = {"states": [{"name": "window"}, {"name": "window-close"}]}
    (heroine / "body-with-novel.gltf").write_bytes(json.dumps(body).encode())
    (assets / "chair-motion.json").write_bytes(json.dumps(chair).encode())
    for part in ("body-with-novel", "face", "hair", "top", "bottom", "jacket", "socks", "cup", "pen"):
        (heroine / f"native-layers-{part}.json").write_bytes(json.dumps(graph).encode())
    (assets / "pomodoro.lua").write_bytes(TIMER.encode())
    (room / "project.azureproject").write_bytes(b'{"runtime":{"input":{"timer-toggle":[84]}}}')
    return assets


class SeatedActionsTests(unittest.TestCase):
    def test_durations_keyboard_and_chair_timing(self):
        with tempfile.TemporaryDirectory() as work:
            assets = project(Path(work))
            keys = {}
            window, leave, _, book, pen, eyes = compile_routes(assets, keys)
            self.assertEqual(list(keys.values()), [[key] for key in range(294, 300)])
            self.assertEqual(window["steps"][0]["chair"], "window")
            self.assertEqual(window["steps"][0]["seconds"], 2.5)
            self.assertNotIn("chair", window["close"][0])
            self.assertEqual([len(r["steps"]) for r in (leave, book, pen)], [2, 4, 4])
            self.assertTrue(eyes["gaze"])
            with self.assertRaisesRegex(ValueError, "already in use"):
                compile_routes(assets, {"timer-toggle": [294]})

    def test_binding_is_repeatable_and_preserves_hardlink_sources(self):
        with tempfile.TemporaryDirectory() as work:
            room = Path(work)
            assets = project(room)
            script = assets / "pomodoro.lua"
            original = room / "source.lua"
            original.hardlink_to(script)
            install(room)
            current = script.read_bytes()
            install(room)
            self.assertEqual(current, script.read_bytes())
            self.assertEqual(original.read_bytes(), TIMER.encode())
            self.assertEqual(current.count(BEGIN.encode()), 5)
            self.assertIn(b"Character_RightEye", current)
            self.assertIn(b"Character_LeftEye", current)
            self.assertEqual(json.loads((room / "project.azureproject").read_bytes())
                             ["runtime"]["input"]["timer-toggle"], [84])

    def test_prop_binding_mismatch_fails_before_install(self):
        with tempfile.TemporaryDirectory() as work:
            room = Path(work)
            assets = project(room)
            (assets / "heroine/native-layers-pen.json").write_bytes(b'{"states":[]}')
            with self.assertRaisesRegex(ValueError, "Inconsistent"):
                install(room)
            self.assertEqual((assets / "pomodoro.lua").read_bytes(), TIMER.encode())
        with self.assertRaisesRegex(ValueError, "anchor"):
            bind_script(TIMER.replace("    settings", "settings"), [])

    def test_grid_matches_all_pairs_across_negative_cell_boundaries(self):
        rng = np.random.default_rng(4820)
        a = rng.normal(0, .055, (25, 3, 3))
        b = rng.normal(0, .055, (32, 3, 3))
        baseline = len(crossing_faces(a, b))
        self.assertGreater(baseline, 0)
        self.assertEqual(TriangleGrid(b).crossings(a), baseline)
        self.assertEqual(TriangleGrid(a).crossings(b), baseline)
        self.assertEqual(TriangleGrid(b).crossings(a + .8), 0)

    def test_one_frame_reading_exit_keeps_seat_and_hem_weights(self):
        names = ["seat", "anim_break_novel_base_start_0-contact", "armrest"]
        for clip in ("anim_break_novel_base_loop", "anim_break_novel_sub_action_end", "idle"):
            values = np.array([[.75, 0., .25]])
            fill_reading_hold(clip, names, values)
            np.testing.assert_array_equal(values, [[.75, float(clip != "idle"), .25]])

    def test_prop_handoff_tracks_event_times_and_rejects_gaps(self):
        bindings = {"acquire": [2, "take"], "release": [3, "give"],
                    "times": {(2, "take"): .25, (3, "give"): .5}}
        clocks = {2: 0, 3: 36}
        self.assertEqual(prop_timing(range(6, 48), clocks, bindings, 24), [6, 48])
        with self.assertRaisesRegex(ValueError, "handoff"):
            prop_timing([6, 7, 47], clocks, bindings, 24)
        with self.assertRaisesRegex(ValueError, "timing"):
            prop_timing(range(10, 48), clocks, bindings, 24)

    def test_busy_actions_do_not_consume_the_first_idle_command(self):
        actions = [{"frame": i, "down": True, "key": key}
                   for i, key in enumerate([295, 294, 296, 297, 298, 299], start=1)]
        history = [0, 192, 192, 186, 186, 0, 0]
        self.assertEqual(check_interruptions(actions, history, [6]), [294, 296, 297, 298])
        with self.assertRaisesRegex(ValueError, "interrupted"):
            check_interruptions(actions, history[:3] + [220] + history[4:], [6])
        with self.assertRaisesRegex(ValueError, "control"):
            check_interruptions(actions, history, [])

    def test_hem_follows_hips_and_excludes_sleeves(self):
        world = np.tile(np.eye(4), (3, 1, 1))
        world[0, 1, 3] = .93
        xyz = np.array([[0., .90, .10], [.35, 1., 0.]])
        skin = SimpleNamespace(
            hips=0, joints=[1, 2], slots=np.array([[0], [1]]), weights=np.ones((2, 1)),
            doc={"nodes": [{}, {"name": "Character_Paka_LB3"}, {"name": "Character_RightArm"}]},
            position=np.column_stack((xyz, np.ones(2))),
            vertices=lambda _: np.array([[0., 1.16, .16], [.35, 1.08, 0.]]),
            vertex_maps=lambda _: world[1:],
        )
        mask = hem_weights(skin)
        delta = drape_pose(skin, world, 1, mask)
        self.assertLess(delta[0, 1], -.15)
        np.testing.assert_array_equal(delta[1], 0.)
        world[0, 1, 3] += .05
        moved = drape_pose(skin, world, 1, mask)
        self.assertAlmostEqual(moved[0, 1] - delta[0, 1], .05)


if __name__ == "__main__":
    unittest.main()
