"""检查海天五镜的机位、曝光输入、太阳时钟和剪辑点。"""
import json
import math
from pathlib import Path
import sys
import tempfile
import unittest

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
