"""检查海天五镜的机位、曝光输入、太阳时钟和剪辑点。"""
import json
import math
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

import cv2
import numpy as np
import check_reef_cycle as cycle

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import ocean_showcase as film
import ocean_review as review


class OceanShowcase(unittest.TestCase):
    def test_review_chapters(self):
        for (_, _, shots), starts in zip(review.MOVIES, [
                [0, 240, 510, 750, 1110], [0, 240, 510, 750], [0, 330, 720, 1050], [0]], strict=True):
            markers = review.chapters(shots)
            self.assertEqual([c["start"] for c in markers], starts)
            for c, shot in zip(markers, shots):
                self.assertTrue(c["start"] < c["preview"] < shot.first + shot.frames)
        self.assertEqual(review.FIXED.frames, 378)
        graph = review.comparison_graph()
        self.assertEqual(graph.count("crop=960:540:80:352"), 2)
        self.assertIn("[top0][top1]hstack", graph)
        self.assertIn("[crop0][crop1]hstack", graph)
        template = Path(review.__file__).with_suffix(".html").read_text(encoding="utf8")
        self.assertEqual(template.count("/*MOVIES*/[]"), 1)

    def test_continuous_fixed_shots(self):
        self.assertEqual([s.name for s in film.SHOTS], ["dawn", "beams", "buoy", "coast", "sunset"])
        self.assertEqual([s.warmup for s in film.SHOTS], [25, 10, 10, 38, 10])
        self.assertEqual(film.FPS, 30)
        self.assertEqual(film.SHOTS[0].first, 0)
        for previous, shot, seconds in zip(film.SHOTS, film.SHOTS[1:], (8, 17, 25, 37)):
            self.assertEqual(previous.first + previous.frames - shot.first, 18)
            self.assertEqual(shot.first + film.DISSOLVE // 2, seconds * film.FPS)
        self.assertEqual(film.SHOTS[-1].first + film.SHOTS[-1].frames, 48 * film.FPS)
        self.assertEqual(film.edit_graph().count("xfade=transition=fade:duration=0.600"), 4)
        self.assertIn("trim=end_frame=1440", film.edit_graph())
        for shot in film.SHOTS:
            args = film.arguments(shot, Path("project"), Path("root"))
            self.assertEqual(int(args[args.index("--capture-frames") + 1]), shot.frames + shot.warmup)
            self.assertIn("--fixed-frame-step", args)
            self.assertEqual(args[args.index("--qa-camera") + 1], "scene")
            if shot.name == "coast":
                self.assertNotIn("--qa-camera-pose", args)
            else:
                self.assertEqual(len(shot.pose), 7)
                self.assertEqual(tuple(map(float, args[-7:])), shot.pose)

    def test_solar_clock_and_weather(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            levels = {}
            for shot in film.SHOTS:
                if shot.project != "OceanClouds":
                    continue
                project = film.prepare(shot, root / shot.name, root)
                level = json.loads((project.parent / "assets/ocean.azurelevel").read_bytes())
                levels[shot.name] = {n["id"]: n["components"] for n in level["nodes"]}
            dawn, beams, sunset = (levels[n] for n in ("dawn", "beams", "sunset"))
            self.assertEqual(dawn["ocean"], beams["ocean"])
            self.assertEqual(dawn["ocean"], sunset["ocean"])
            self.assertEqual(dawn["clouds"]["azure.volumetric-cloud"]["data"]["coverage"], .17)
            self.assertEqual(beams["clouds"]["azure.volumetric-cloud"]["data"]["coverage"], .635)
            self.assertNotIn("azure.script", dawn["sky"])
            self.assertIn("azure.sun-orientation", sunset["sky"])
            shot = film.SHOTS[-1]
            params = film.solar_parameters(shot)
            script = (root / "sunset/assets/solar-cycle.lua").read_text(encoding="utf8")
            for name, value in params.items():
                self.assertIn(f"local {name} = {value}\n", script)
            for frame, expected in [(0, 1.65), (shot.frames - 1, -6.10)]:
                elapsed = (frame + shot.warmup + 1) / film.FPS
                self.assertAlmostEqual(15 * (18 - params["startHour"]) - 360 * elapsed / params["periodSeconds"],
                                       expected)

    def test_missing_assets_and_unrecognised_solar_script(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            with self.assertRaises(FileNotFoundError):
                film.prepare(film.SHOTS[3], root / "project", root)
            scene = film.ENGINE / "projects/OceanClouds/assets/ocean.azurelevel"
            script = root / "clock.lua"
            script.write_text("local periodSeconds = 60\n", encoding="utf8")
            with self.assertRaises(ValueError):
                film.apply_weather(film.SHOTS[-1], json.loads(scene.read_bytes()), script)

    def test_independent_edits(self):
        self.assertEqual([s.name for s in film.OFFSHORE], ["dawn", "beams", "buoy", "sunset"])
        self.assertEqual(film.OFFSHORE[-1].first, 741)
        self.assertEqual(film.edit_graph(film.OFFSHORE).count("xfade="), 3)
        self.assertIn("trim=end_frame=1080", film.edit_graph(film.OFFSHORE))
        self.assertEqual([s.name for s in film.TOUR], ["wide", "rock", "foam", "tide"])
        self.assertEqual(sum(s.frames for s in film.TOUR), 1380)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            coast = root / "base"
            (coast / "assets").mkdir(parents=True)
            source = film.ENGINE / "projects/OceanCoast"
            for f in ["project.azureproject", "assets/coast.azurelevel"]:
                (coast / f).write_bytes((source / f).read_bytes())
            (coast / "assets/shore.gltf").touch()
            start = 0
            for shot in film.TOUR:
                self.assertEqual((shot.fps, shot.warmup, shot.first), (60, 24, start))
                start += shot.frames
                project = film.prepare(shot, root / shot.name, coast)
                args = film.arguments(shot, project, project.parent)
                self.assertNotIn("--qa-camera-pose", args)
                self.assertTrue(Path(args[args.index("--game-actions") + 1]).exists())
                self.assertEqual(args[args.index("--capture-fps") + 1], "60")
                self.assertIn("bt709", film.encode_options(shot))
                level = json.loads((project.parent / "assets/coast.azurelevel").read_bytes())
                cam = next(n["components"] for n in level["nodes"] if n["id"] == "camera")
                self.assertEqual(cam["azure.camera"]["data"]["fieldOfView"], shot.pose[6])
                self.assertEqual(cam["azure.script"]["data"]["asset"], "assets:/drift.lua")
                self.assertTrue((project.parent / "assets/drift.lua.azmeta").exists())
                self.assertEqual((project.parent / "assets/drift.lua").read_text(), film.camera_script(shot))
            self.assertFalse((coast / "assets/drift.lua").exists())

    def test_uninterrupted_shore_cycle(self):
        self.assertEqual([s.name for s in film.CYCLES], ["reef", "channels"])
        self.assertEqual(len({s.pose for s in film.CYCLES}), 2)
        starts = []
        for shot in film.CYCLES:
            self.assertEqual((shot.first, shot.frames, shot.warmup, shot.fps), (0, 540, 36, 60))
            self.assertFalse(shot.end_pose)
            args = film.arguments(shot, Path("project"), Path("root"))
            self.assertIn("--fixed-frame-step", args)
            self.assertEqual(tuple(map(float, args[-7:])), shot.pose)
            self.assertEqual(args[args.index("--capture-frames") + 1], str(shot.frames + shot.warmup))
            self.assertEqual(args[args.index("--capture-fps") + 1], str(shot.fps))
            self.assertNotIn("--game-actions", args)
            enc = film.encode_options(shot)
            self.assertIn("bt709", enc)
            self.assertIn("yuv420p", enc[enc.index("-vf") + 1])
            self.assertFalse(any(token in " ".join(enc) for token in ("fade=", "tpad=", "setpts=", "fps=")))
            phases = review.cycle_chapters(shot)
            self.assertEqual(len(phases), 5)
            starts.append([c["start"] for c in phases])
            self.assertEqual(starts[-1][0], 0)
            for phase, end in zip(phases, starts[-1][1:] + [shot.frames]):
                self.assertTrue(phase["start"] <= phase["preview"] < end)
            self.assertGreaterEqual(shot.frames - phases[-1]["start"], shot.fps)
        self.assertEqual(*starts)

    def test_cycle_rejects_inactive_obstacles(self):
        source = film.ENGINE / "projects/OceanCoast"
        film.check_cycle_input(source)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "assets").mkdir()
            path = "assets/coast.azurelevel"
            data = json.loads((source / path).read_bytes())
            node = next(n for n in data["nodes"] if "azure.shore-obstacle" in n["components"])
            node["components"]["azure.shore-obstacle"]["data"]["enabled"] = False
            (root / path).write_text(json.dumps(data), encoding="utf8")
            with self.assertRaises(ValueError):
                film.check_cycle_input(root)

    def test_extended_cut_preserves_original_tour_and_entire_reef(self):
        shots = film.COAST_CYCLE
        self.assertEqual(shots[:-1], film.TOUR)
        self.assertEqual([c["start"] for c in review.chapters(shots)], [0, 330, 720, 1050, 1380])
        self.assertEqual(shots[-1].first + shots[-1].frames, 32 * 60)
        self.assertEqual(shots[-1].pose, film.CYCLES[0].pose)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            movie = root / "reef.mp4"
            movie.write_bytes(b"matched")
            report = dict(fps=60, frames=540, sha256=film.digest(movie), shots=[film.CYCLES[0].record()])
            movie.with_suffix(".json").write_text(json.dumps(report), encoding="utf8")
            lines = film.coast_playlist(root, shots).splitlines()
            self.assertEqual(lines[1:-1], [f"file {s.name}/clip.mp4" for s in film.TOUR])
            self.assertEqual(lines[-1], "file reef.mp4")
            with self.assertRaises(ValueError):
                film.checked_report(movie, (film.CYCLES[1],))
            movie.write_bytes(b"changed")
            with self.assertRaises(ValueError):
                film.coast_playlist(root, shots)

    def test_control_switches_only_the_bed_in_a_copy(self):
        self.assertEqual(film.CONTROL.pose, film.CYCLES[0].pose)
        self.assertEqual(film.CONTROL.warmup, film.CYCLES[0].warmup)
        self.assertEqual(film.CONTROL.frames, film.CYCLES[0].frames)
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            source = folder / "source"
            (source / "assets").mkdir(parents=True)
            for f in ("project.azureproject", film.COAST_LEVEL):
                (source / f).write_bytes((film.ENGINE / "projects/OceanCoast" / f).read_bytes())
            (source / "assets/shore.gltf").touch()
            project = film.prepare(film.CONTROL, folder / "off", source).parent
            film.check_cycle_input(source)
            film.check_cycle_input(project, enabled=False)
            with self.assertRaises(ValueError):
                film.check_cycle_input(project)
            level = json.loads((project / film.COAST_LEVEL).read_bytes())
            for node in level["nodes"]:
                if "azure.shore-obstacle" in node.get("components", {}):
                    node["components"]["azure.shore-obstacle"]["data"]["enabled"] = True
            self.assertEqual(level, film.cycle_scene(True))

    def test_foam_must_appear_and_fade_on_the_return(self):
        amounts = [0]*7 + [1, 15, 39, 62, 80, 54, 39, 20, 8, 3, 1]
        trial = [(v, v//2) for v in amounts for _ in range(30)]
        result = cycle.assess(trial, 1000)
        self.assertEqual(result["white"]["peakFrame"], 330)
        self.assertAlmostEqual(result["white"]["decline"], 1 - 1/80)
        for invalid in (trial[:-1], [(0, 0)] * 540, trial[:390] + [(0, 0)] * 150,
                        trial[:450] + [(40, 20)] * 90, trial[::-1]):
            with self.assertRaises(ValueError):
                cycle.assess(invalid, 1000)

    def test_cut_must_match_from_the_first_pixel_of_the_fixed_take(self):
        self.assertEqual(cycle.CUT_START, film.COAST_CYCLE[-1].first)
        self.assertEqual(cycle.FRAMES, film.COAST_CYCLE[-1].frames)
        reference, cut = Mock(), Mock()
        for video, count in ((reference, 540), (cut, 1920)):
            video.get.side_effect = {cv2.CAP_PROP_FPS: 60, cv2.CAP_PROP_FRAME_COUNT: count}.__getitem__
        raw = np.full((1080, 1920, 3), 128, np.uint8)
        changed = raw.copy()
        changed[0, 0, 0] += 1
        reference.read.return_value = True, raw
        cut.read.return_value = True, changed
        with patch.object(cv2, "VideoCapture", side_effect=[reference, cut]):
            with self.assertRaisesRegex(ValueError, "1380 帧与低机位第 0 帧不同"):
                cycle.inspect(Path("reef.mp4"), "reef", cut=Path("coast-cycle.mp4"))
        self.assertEqual(cut.grab.call_count, cycle.CUT_START)
        cut.release.assert_called_once()
        reference.release.assert_called_once()

    def test_runtime_rejects_static_and_missing_camera(self):
        shot = film.TOUR[0]
        frames = [dict(frame=i + 1, camera=[i, 1, 2]) for i in range(shot.warmup + shot.frames)]
        report = dict(activeScripts=1, scriptErrors=[], routeFrames=frames)
        film.check_runtime(shot, report)
        for invalid in [dict(activeScripts=0), dict(scriptErrors=["error"]), dict(routeFrames=frames[1:]),
                        dict(routeFrames=[dict(row, camera=[1, 2, 3]) for row in frames])]:
            with self.assertRaises(ValueError):
                film.check_runtime(shot, {**report, **invalid})

    def test_native_size_and_camera(self):
        shot = film.SHOTS[0]
        native = dict(width=1920, height=1080, sceneRenderWidth=1920, sceneRenderHeight=1080,
                      fps=30, capturedFrames=274, renderedFrames=274, diagnosticView="beauty",
                      qaIsolation="beauty", qaCamera="scene", hudEnabled=False,
                      cameraLens=dict(verticalFovRadians=math.radians(40)),
                      qaCameraPosition=list(shot.pose[:3]), qaCameraTarget=[-1257.39, .752394, 47.137])
        film.check_capture(shot, native)
        for invalid in (dict(hudEnabled=True), dict(sceneRenderHeight=720), dict(qaCamera="orbit"),
                        dict(qaIsolation="depth"), dict(capturedFrames=273), dict(renderedFrames=275),
                        dict(cameraLens=dict(verticalFovRadians=1.1)), dict(qaCameraTarget=[1, 2, 3]),
                        dict(qaCameraPosition=[0, 0, 0]), dict(qaCameraTarget=[float("nan")] * 3)):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                film.check_capture(shot, {**native, **invalid})

    def test_reused_model_does_not_hide_changed_level(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            project = root / "project"
            assets = project / "assets"
            assets.mkdir(parents=True)
            (project / "project.azureproject").write_text("{}")
            (assets / "shore.gltf").write_bytes(b"mesh")
            level = assets / "coast.azurelevel"
            level.write_text('{"windDirectionDegrees":18}')
            (root / "inputs.json").write_text(json.dumps(dict(project=film.project_inputs(project))))
            film.check_inputs(root)
            level.write_text('{"windDirectionDegrees":68}')
            with self.assertRaisesRegex(ValueError, "coast.azurelevel"):
                film.check_inputs(root)
            level.unlink()
            with self.assertRaisesRegex(ValueError, "coast.azurelevel"):
                film.check_inputs(root)

    def test_no_missing_or_padded_frames(self):
        self.assertNotIn("tpad=", film.edit_graph())
        shot = film.Shot("coast", "OceanCoast", 0, 2, 1)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for i in (0, 2):
                (root / f"frame_{i:06d}.png").write_bytes(b"frame")
            with self.assertRaises(ValueError):
                film.check_sequence(shot, root)
            middle = root / "frame_000001.png"
            middle.touch()
            with self.assertRaises(ValueError):
                film.check_sequence(shot, root)
            middle.write_bytes(b"frame")
            film.check_sequence(shot, root)
            (root / "frame_000003.png").write_bytes(b"extra")
            with self.assertRaises(ValueError):
                film.check_sequence(shot, root)


if __name__ == "__main__":
    unittest.main()
