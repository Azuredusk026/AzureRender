"""原生 PNG、编码时间基、镜头轨迹和逐帧验收的错误边界。"""
from io import BytesIO
import math
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import Mock, patch

import numpy as np
from PIL import Image

from check_film import check_framing, check_seam, check_window, scan, verify_times
from observatory_film import ACTORS, DIVE, KEYS, LEVEL, check_clocks, command, match_route, trajectory
from observatory_review import (CONTROL_FRAMES, HABITAT, STILLS, copy_motion, make_closeups, motion_file,
                                reel_chapters, sky_reels)
from observatory_views import VIEWS, sequence
from stream_capture import FRAME_TIMEOUT, PRODUCER_RATE, frame_bytes, pipe_command, record, watch_spool
from ocean_showcase import OFFSHORE, SHOTS, Shot, encode_options


class FilmTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def test_native_png_is_verified_without_reencoding(self):
        memory = BytesIO()
        Image.new("RGBA", (1920, 1080), (255, 20, 3, 0)).save(memory, "PNG")
        path = self.folder / "frame_000036.png"
        data = memory.getvalue()
        path.write_bytes(data)
        self.assertEqual(frame_bytes(path, Mock(), time.monotonic()), data)
        for mode, size, fmt in [("RGBA", (1920, 1081), "PNG"), ("RGB", (1920, 1080), "PNG")]:
            Image.new(mode, size).save(path, fmt)
            with self.assertRaises(ValueError):
                frame_bytes(path, Mock(), time.monotonic())
        corrupted = bytearray(data)
        corrupted[data.index(b"IDAT") + 8] ^= 1
        path.write_bytes(corrupted)
        with self.assertRaises((SyntaxError, OSError)):
            frame_bytes(path, Mock(), time.monotonic())

    def test_chapters_open_on_the_first_unmixed_frame(self):
        self.assertEqual(sky_reels(self.folder, self.folder, None), [])
        for shots, expected in ((SHOTS, [0, 249, 519, 759, 1119]), (OFFSHORE, [0, 249, 519, 759])):
            chapters = reel_chapters(shots)
            self.assertEqual([c["frame"] for c in chapters], expected)
            for shot, frame in zip(shots, expected, strict=True):
                self.assertLessEqual(shot.first, frame)
                self.assertLess(frame, shot.first + shot.frames)
            self.assertEqual(chapters[-1]["title"], "日落至暮光")

    def test_incomplete_png_and_stopped_producer(self):
        path = self.folder / "frame_000001.png"
        producer = Mock()
        producer.poll.return_value = 1
        with self.assertRaisesRegex(RuntimeError, "退出码 1"):
            frame_bytes(path, producer, time.monotonic() + 5)
        path.write_bytes(b"not yet a complete PNG")
        with self.assertRaises(RuntimeError):
            frame_bytes(path, producer, time.monotonic())
        with path.open("wb") as file:
            file.truncate(9 * 2**20 + 1)
        with self.assertRaises(ValueError):
            frame_bytes(path, producer, time.monotonic())

    def test_stream_will_not_consume_an_existing_directory(self):
        frames = self.folder / "frames"
        frames.mkdir()
        path = frames / "frame_000001.png"
        path.write_bytes(b"original")
        with self.assertRaisesRegex(ValueError, "全新"):
            record(self.folder, DIVE, [], [], KEYS)
        self.assertEqual(path.read_bytes(), b"original")

    def test_capture_steps_are_independent_of_producer_pacing(self):
        args = command(self.folder / "AzurePlayer", self.folder, 1476)
        self.assertEqual(args[args.index("--capture-frames") + 1], "1476")
        self.assertEqual(args[args.index("--capture-fps") + 1], "60")
        self.assertIn(f"runtime.maxFrameRate={PRODUCER_RATE}", args)
        self.assertIn("--fixed-frame-step", args)
        self.assertEqual(DIVE.warmup + DIVE.frames, 1476)
        self.assertEqual(len(CONTROL_FRAMES), len(set(CONTROL_FRAMES)))
        self.assertTrue(set(CONTROL_FRAMES) <= set(KEYS))
        self.assertEqual(len(STILLS), len({key for _, key, _ in STILLS}))
        self.assertTrue({number for number, _, _ in STILLS} <= set(CONTROL_FRAMES))
        self.assertTrue({number for _, number in HABITAT} <= {n for n, _, _ in STILLS})
        for fps in (30, 60):
            shot = Shot("test", "sample", 0, 90, 36, fps=fps)
            enc = pipe_command("ffmpeg", "movie.mp4", fps, encode_options(shot, bt709=fps == 60))
            self.assertEqual(enc[enc.index("-framerate") + 1], str(fps))
            self.assertEqual(enc[enc.index("-fps_mode") + 1], "passthrough")
            self.assertEqual(enc[enc.index("-frames:v") + 1], "90")
            self.assertIn("-an", enc)
            self.assertNotIn("-r", enc)
            self.assertIn("bt709" if fps == 60 else "yuv444p", enc)

    def test_producer_limit_does_not_change_time_or_frame_count(self):
        base = command(self.folder / "AzurePlayer", self.folder, 1246)
        for rate in (1, 8, 13, PRODUCER_RATE):
            args = command(self.folder / "AzurePlayer", self.folder, 1246, producer_rate=rate)
            self.assertIn(f"runtime.maxFrameRate={rate}", args)
            args[args.index("--set")+1] = base[base.index("--set")+1]
            self.assertEqual(args, base)
        for rate in (0, True, 8.5, PRODUCER_RATE+1):
            with self.subTest(rate=rate), self.assertRaises(ValueError):
                command(self.folder / "AzurePlayer", self.folder, 1246, producer_rate=rate)

    def test_spool_releases_both_processes_on_stall_pressure_or_encoder_failure(self):
        path = self.folder / "frame_000001.png"
        path.write_bytes(b"native")
        for case in ("停滞", "超过", "提前退出", "保留"):
            with self.subTest(case=case):
                producer, consumer, stop = Mock(), Mock(), Mock()
                producer.poll.return_value = None
                consumer.poll.return_value = 1 if case == "提前退出" else None
                stop.wait.side_effect = [False, True]
                stats = dict(peakBytes=0, samplingSeconds=.2, sentFrames=17)
                errors = []
                keep = set() if case == "超过" else {path.name}
                elapsed = FRAME_TIMEOUT if case == "停滞" else 1
                with patch("stream_capture.time.monotonic", side_effect=[0, elapsed]), \
                        patch("stream_capture.SPOOL_LIMIT", 5):
                    watch_spool(self.folder, keep, producer, consumer, stop, errors, stats)
                if case == "保留":
                    self.assertFalse(errors)
                    self.assertEqual(stats["peakBytes"], 0)
                    producer.terminate.assert_not_called()
                    consumer.terminate.assert_not_called()
                else:
                    self.assertEqual(len(errors), 1)
                    self.assertIn(case, str(errors[0]))
                    producer.terminate.assert_called_once()
                    self.assertEqual(consumer.terminate.call_count, int(case != "提前退出"))
                self.assertEqual(path.read_bytes(), b"native")

    def test_timestamps_size_and_duplicates(self):
        def row(pts, key, duration=256):
            return f"0, {pts}, {pts}, {duration}, 3110400, {key * 64}\n"
        header = "#tb 0: 1/15360\n"
        first, second = row(0, "a"), row(256, "b")
        result = verify_times(header + first + second, 2)
        self.assertEqual((result["frames"], result["timeBase"]), (2, [1, 15360]))
        for invalid in ["", row(256, "a"), row(255, "b"), row(512, "b"), row(256, "b", 0),
                        row(256, "g"), second.replace("3110400", "12"), second.split(", b")[0],
                        second + row(512, "c")]:
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                verify_times(header + first + invalid, 2)
        for bad in ("", "#tb 0: 0/0\n", "#tb 0: 1/60\n"):
            with self.assertRaises(ValueError):
                verify_times(bad + first + second, 2)

    def test_black_overexposed_and_broken_cuts(self):
        frame = np.full((135, 240, 3), 100, np.uint8)
        previous, values = scan(frame, None)
        self.assertEqual(values, [100., 0., 0.])
        for level in (0, 180, 255):
            with self.assertRaises(ValueError):
                scan(np.full_like(frame, level), previous)
        frame[:28] = 253
        with self.assertRaises(ValueError):
            scan(frame, None)

    def test_daylight_waterline_detects_black_seams_only(self):
        image = np.full((270, 480, 3), (20, 85, 130), dtype=np.uint8)
        self.assertEqual(check_seam(image, 273), 0)
        image[60:92, 100:340] = 4
        self.assertEqual(check_seam(image, 273), 0)  # 深色浮标护壳
        image[165, 245:250] = 0
        self.assertEqual(check_seam(image, 273), 5)
        for x in range(75, 380):
            y = 200 - x // 9
            image[y:y+2, x] = 7
        with self.assertRaisesRegex(ValueError, "273.*305"):
            check_seam(image, 273)

    def test_only_the_identified_dry_hull_can_explain_a_black_band(self):
        from check_film import dry_hull, seam_size

        water = np.full((270, 480, 3), (237, 205, 26), np.uint8)
        marker = np.zeros_like(water)
        dark = np.full_like(water, (30, 88, 152))
        dark[78:81, 147:327] = 6
        self.assertEqual(seam_size(dark), 180)
        # 材质即使被水面反射，水面上的黑缝也必须报告。
        marker[70:90, 137:337] = (232, 10, 220)
        with self.assertRaisesRegex(ValueError, "180"):
            check_seam(dark, 270, dry_hull(water, marker))
        air = water.copy()
        air[70:90, 137:337] = 17
        with self.assertRaisesRegex(ValueError, "180"):
            check_seam(dark, 270, dry_hull(air, np.zeros_like(marker)))
        hull = dry_hull(air, marker)
        self.assertEqual(check_seam(dark, 270, hull), 0)
        # 护圈与浪面相接时，每条视线只按本像素的界面类别判定。
        air[81:] = water[81:]
        contact = dry_hull(air, marker)
        self.assertTrue(contact[80, 153])
        self.assertFalse(contact[81, 153])
        self.assertFalse(contact[80, 137])  # 标记边缘的泛光
        self.assertEqual(check_seam(dark, 270, contact), 0)
        dark[81, 147:327] = 0
        with self.assertRaisesRegex(ValueError, "180"):
            check_seam(dark, 270, contact)
        dark[81, 147:327] = (30, 88, 152)
        dark[124:126, 117:254] = 0
        with self.assertRaisesRegex(ValueError, "137"):
            check_seam(dark, 270, hull)
        with self.assertRaises(ValueError):
            dry_hull(air, marker[1:])
        with self.assertRaises(ValueError):
            check_seam(dark, 270, hull[:-1])

    def test_decoded_frame_bytes_are_separate_from_the_seam_measurements(self):
        from contextlib import nullcontext
        import json
        from check_film import decode

        frame = np.full((1080, 1920, 3), (22, 68, 155), np.uint8)
        frame[365:369, 777:971] = 6
        (self.folder / "frames").mkdir()
        Image.fromarray(frame).save(self.folder / "frames/frame_000000.png")
        air, buoy = self.folder / "boundary.png", self.folder / "buoy.png"
        Image.new("RGB", (1920, 1080), (17, 17, 17)).save(air)
        Image.new("RGB", (1920, 1080), (220, 4, 230)).save(buoy)
        controls = {0: dict(boundary=air, buoy=buoy)}

        def playback(command, *, stdout, stderr):
            path = Path(command[command.index("sha256") + 1])
            path.write_text("#tb 0: 1/60\n0, 0, 0, 1, 3110400, " + "a"*64, encoding="utf8")
            stderr.write(b"Video: h264, yuv420p(tv, bt709), 1920x1080, 60 fps")
            player = Mock(stdout=BytesIO(frame.tobytes()))
            player.wait.return_value = player.poll.return_value = 0
            return nullcontext(player)

        with patch("check_film.ffmpeg", return_value="test"), patch("check_film.subprocess.Popen", playback):
            def review(**kwargs):
                result = decode(self.folder / "dive.mp4", self.folder, 1, [0], warmup=0, **kwargs)
                return json.loads(json.dumps(result))

            self.assertEqual(review(waterline=())["rawSeamSpans"], {})
            with self.assertRaisesRegex(ValueError, "194"):
                review(waterline=[0])
            result = review(waterline=[0], controls=controls)
            self.assertEqual(result["seamPixels"], {"0": 0})
            self.assertEqual(result["nativeSeamPixels"], {"0": 0})
            spans = result["rawSeamSpans"]["0"]
            self.assertEqual((spans["decoded"], spans["native"]), (194, 194))

    def test_buoy_signal_changes_only_emission(self):
        from capture_waterline import signal

        material = {"emissiveFactor": [.38]*3, "emissiveTexture": {"index": 3}, "name": "float"}
        model = {"materials": [material], "meshes": [7]}
        signal(model)
        self.assertEqual(model, {"materials": [{"name": "float", "emissiveFactor": [1., 0., 1.]}],
                                 "meshes": [7]})
        with self.assertRaises(ValueError):
            signal(model)
        with self.assertRaises(ValueError):
            signal({"materials": [material, material]})

    @staticmethod
    def poses(frame):
        return [dict(node=name, clip=0, time=phase*.021+frame/60.)
                for phase, name in enumerate(sorted(ACTORS))]

    def test_fixed_views_require_native_camera_and_continuous_animation(self):
        self.assertEqual(make_closeups(self.folder, None, {}, None), [])
        self.assertEqual(len(VIEWS), len({view.name for view in VIEWS}))
        for view in VIEWS:
            self.assertAlmostEqual(np.linalg.norm(view.forward), 1.)
            self.assertTrue(0 < view.frame < DIVE.frames + DIVE.warmup)
        view = VIEWS[0]
        rows = [dict(frame=i+1, levelReference=LEVEL, levelRevision=1, loading=False, loadError="",
                     camera=list(view.eye), target=np.add(view.eye, view.forward).tolist(),
                     scriptErrors=[], presentationErrors=[], viewFovRadians=np.deg2rad(view.fov),
                     animations=self.poses(i)) for i in range(view.frame + 3)]
        report = dict(fixedSteps=len(rows)-1, scene="ocean-observatory", routeFrames=rows, activeScripts=1,
                      scriptErrors=[], presentationErrors=[],
                      sceneUpscaling=dict(path="native", enabled=False, scalePercent=100,
                                          renderWidth=1920, renderHeight=1080))
        view.verify(report)
        for obj, field, bad in ((report, "activeScripts", 2), (report["sceneUpscaling"], "renderHeight", 720),
                                (rows[1], "camera", [0., 0., 0.]), (rows[1], "target", list(view.eye)),
                                (rows[1], "viewFovRadians", 1.), (rows[1], "levelReference", "assets:/ocean.azurelevel"),
                                (rows[1]["animations"][0], "time", 12.), (rows[2], "presentationErrors", ["error"])):
            saved = obj[field]
            obj[field] = bad
            with self.subTest(field=field), self.assertRaises(ValueError):
                view.verify(report)
            obj[field] = saved

    def test_motion_matches_the_still_frame(self):
        for view in VIEWS:
            shot, keys = sequence(view)
            self.assertEqual((shot.fps, shot.frames), (60, 360))
            self.assertEqual(keys, sorted(set(keys)))
            self.assertIn(view.frame, keys)
            self.assertEqual(keys[0], shot.warmup)
            self.assertEqual(keys[-1], shot.warmup+shot.frames-1)
            self.assertEqual(view.frame-shot.warmup, min(180, view.frame))
            with self.assertRaises(ValueError):
                view.verify({}, count=view.frame)

    def test_optional_clip_binds_its_still_and_checksums(self):
        from observatory_film import digest, write

        view = VIEWS[-1]
        shot, keys = sequence(view)
        path = motion_file(self.folder, view)
        still = self.folder / "photo.png"
        inputs = dict(source="source", project="project", shaders="shaders", player="player")
        report = {"routeFrames": [dict(frame=1)]}

        def collect():
            return copy_motion(self.folder, self.folder, view, inputs, still, report)

        self.assertEqual(collect(), {})
        path.parent.mkdir()
        path.write_bytes(b"movie")
        still.write_bytes(b"photo")
        write(path.parent / "inputs.json", inputs)
        write(path.parent / "png-sha256.json", [])
        write(path.parent / "runtime.json", report)
        proof = dict(shot=shot.record(), frames=shot.frames, referenceFrame=view.frame,
                     reference=digest(still), pictures=digest(path.parent / "png-sha256.json"),
                     runtime=digest(path.parent / "runtime.json"), sha256=digest(path),
                     meanErrors={i-shot.warmup: 2. for i in keys})
        write(path.parent / "verification.json", proof)
        with patch("observatory_views.View.verify") as verify:
            clip = collect()
            verify.assert_called_once_with(report, count=shot.warmup+shot.frames)
            self.assertEqual(clip, dict(movie="reef-shoal.mp4", seconds=6, stillFrame=180))
            self.assertEqual((self.folder / clip["movie"]).read_bytes(), b"movie")
            for entry in (path, still, path.parent / "png-sha256.json", path.parent / "runtime.json"):
                data = entry.read_bytes()
                entry.write_bytes(b"modified")
                with self.subTest(entry=entry), self.assertRaises(ValueError):
                    collect()
                entry.write_bytes(data)
            inputs["player"] = "other"
            with self.assertRaises(ValueError):
                collect()

    def test_only_selected_animators_can_disappear(self):
        records = self.poses(0)
        baseline = [dict(frame=1, animations=records)]
        for mode, name in (("meadow", "fusilier-"), ("school", "meadow")):
            subset = [r.copy() for r in records if r["node"].startswith(name)]
            actual = [dict(frame=1, animations=subset)]
            match_route(baseline, actual, mode)
            with self.assertRaises(ValueError):
                match_route(baseline, actual, "shadow")
            with self.assertRaises(ValueError):
                match_route(baseline, [dict(frame=2, animations=subset)], mode)
            subset[0]["time"] += .01
            with self.assertRaises(ValueError):
                match_route(baseline, actual, mode)
        for invalid in (records[:-1], records+records[:1]):
            with self.assertRaises(ValueError):
                check_clocks([dict(animations=invalid)], 60)
        records[0]["time"] = records[1]["time"]
        with self.assertRaises(ValueError):
            check_clocks(baseline, 60)

    def test_staged_dive_binds_the_recording_to_the_prepared_inputs(self):
        import observatory_film as film

        player = self.folder / "AzurePlayer.exe"
        expected = {"source": {"model": "same"}, "project": {"model": "same"}, "player": "frozen"}
        root = self.folder / "test" / "pilot"

        def prepare(path, source):
            self.assertEqual(path, root)
            (path / "project").mkdir()
            return path / "project"

        def shoot(path, shot, executable, movie, initial, keys, *, producer_rate):
            self.assertEqual((shot.frames, shot.warmup, producer_rate), (120, 36, 13))
            self.assertEqual(initial, expected)
            (path / "frames").mkdir()
            movie.write_bytes(b"recording")
            film.write(path / "inputs.json", initial)
            film.write(path / "runtime.json", {"scene": "pilot"})
            film.write(path / "commands.json", {})
            film.write(path / "png-sha256.json", ["mock"]*156)
            film.write(path / "frames/capture_manifest.json", {})
            return ["frame_000036.png", "frame_000155.png"]

        def step(phase):
            film.capture(self.folder, "test", player, True, phase=phase, producer_rate=13)

        with patch.object(film, "reserve"), patch.object(film, "prepare", side_effect=prepare) as copies, \
                patch.object(film, "inputs", return_value=expected) as read_inputs, \
                patch.object(film, "record_take", side_effect=shoot) as records, \
                patch.object(film, "trajectory", return_value={"maxStep": .01}):
            with self.assertRaisesRegex(ValueError, "prepare"):
                step("record")
            step("prepare")
            with self.assertRaisesRegex(ValueError, "录制未完成"):
                step("verify")
            read_inputs.return_value = dict(expected, player="different")
            with self.assertRaises(ValueError):
                step("record")
            records.assert_not_called()
            read_inputs.return_value = expected
            step("record")
            step("verify")
            copies.assert_called_once()
            records.assert_called_once()
            proof = film.read(root.parent / "pilot.json")
            self.assertEqual(proof["inputs"], expected)
            self.assertEqual(proof["frames"], 120)
            movie = root.parent / "pilot.mp4"
            movie.write_bytes(b"swapped")
            with self.assertRaises(ValueError):
                step("verify")

    def test_optional_anchor_and_window_views_are_independent(self):
        from observatory_views import gallery_views

        primary = {view.name for view in gallery_views(self.folder)}
        self.assertEqual(primary, {"garden", "rock", "shell", "gully", "camera", "shoal"})
        (self.folder / "mooring-motion").mkdir()
        with self.assertRaises(ValueError):
            gallery_views(self.folder)
        (self.folder / "mooring").mkdir()
        self.assertEqual({v.name for v in gallery_views(self.folder)}, primary | {"mooring"})
        (self.folder / "window").mkdir()
        entries = {v.name: v for v in gallery_views(self.folder)}
        self.assertEqual(entries.keys(), primary | {"mooring", "window"})
        (self.folder / "links").mkdir()
        entries = {v.name: v for v in gallery_views(self.folder)}
        self.assertEqual(entries.keys(), primary | {"mooring", "links", "window"})
        self.assertLess(entries["links"].fov, entries["mooring"].fov)
        top = entries["window"]
        self.assertLess(math.acos(top.forward[1]) + math.asin(1/1.333), math.radians(top.fov)/2)
        self.assertGreater(top.forward[1], .99)
        for name in ("window", "mooring", "links"):
            shot, keys = sequence(entries[name])
            self.assertEqual((shot.frames, shot.fps), (360, 60))
            self.assertIn(entries[name].frame, keys)

    def test_previous_plate_must_match_frame_and_digest(self):
        from observatory_film import digest, write
        from observatory_review import copy_previous
        output = self.folder / "out"
        output.mkdir()
        self.assertFalse(copy_previous(output, None))
        report = dict(frames=1440, fps=60, warmup=36, width=1920, height=1080, stills=[], sha256={})
        for number, key, label in STILLS:
            stem = "still-" + key
            report["stills"].append(dict(name=stem, label=label, frame=number-DIVE.warmup))
            image = self.folder / (stem + ".png")
            Image.new("RGB", (1920, 1080), (number % 255, 96, 144)).save(image)
            report["sha256"][image.name] = digest(image)
        path = self.folder / "Observatory.json"
        write(path, report)
        copies = copy_previous(output, self.folder)
        self.assertTrue(copies and (output / "prior-surface.png").exists())
        surface = next(s for s in report["stills"] if s["name"] == "still-surface")
        surface["frame"] += 1
        write(path, report)
        with self.assertRaises(ValueError):
            copy_previous(output, self.folder)
        surface["frame"] -= 1
        report["sha256"]["still-surface.png"] = "0"*64
        write(path, report)
        with self.assertRaises(ValueError):
            copy_previous(output, self.folder)

    def test_comparison_movies_are_bound_to_both_sources(self):
        from observatory_film import digest, write
        from observatory_review import comparison_reels

        folder, prior, latest = (self.folder / p for p in ("pairs", "prior", "latest"))
        for path in (folder, prior, latest):
            path.mkdir()
        self.assertEqual(comparison_reels(self.folder, latest, None, None, {}), [])
        with self.assertRaises(ValueError):
            comparison_reels(self.folder, latest, None, folder, {})
        for path in (prior, latest):
            (path / "underwater.mp4").write_bytes(path.name.encode("ascii"))
        hashes = [digest(path / "underwater.mp4") for path in (prior, latest)]
        write(prior / "Observatory.json", {"sha256": {"underwater.mp4": hashes[0]}})
        movie = folder / "paired.mp4"
        movie.write_bytes(b"verified two-shot")
        proof = dict(inputs=hashes, frames=1440, rate=60, width=1920, height=656, sha256=digest(movie))
        report = folder / "paired.json"
        write(report, proof)
        with patch("observatory_review.reserve"):
            def attach():
                return comparison_reels(self.folder, latest, prior, folder, {})

            reels = attach()
            self.assertEqual([movie["comparison"] for movie in reels], ["film"])
            self.assertEqual(reels[0]["sources"], hashes)
            self.assertEqual(digest(latest / "paired.mp4"), proof["sha256"])
            for key, invalid in (("frames", 1439), ("inputs", hashes[::-1]), ("sha256", "0"*64), ("height", 1080)):
                write(report, {**proof, key: invalid})
                with self.subTest(key=key), self.assertRaises(ValueError):
                    attach()
            write(report, proof)
            (prior / "underwater.mp4").write_bytes(b"replaced")
            with self.assertRaises(ValueError):
                attach()

    def test_comparison_clock_checks_the_full_split_frame(self):
        from compare_dives import check_pair

        def row(i, size=1920*656*3//2):
            return f"0, {i}, {i}, 1, {size}, {i:064x}"
        head = "#tb 0: 1/60\n#dimensions 0: 1920x656\n"
        log = "\n".join(row(i) for i in range(3))
        self.assertEqual(check_pair(head + log, 3)["frames"], 3)
        for error in (head + log + "\n" + row(3), head + log.replace(row(2), row(1)),
                      head.replace("1920x656", "960x1312") + log, head + log.replace(row(2), row(2, 1280)),
                      head.replace("1/60", "1/30") + log):
            with self.assertRaises(ValueError):
                check_pair(error, 3)

    def test_comparison_duration_includes_the_final_frame(self):
        from compare_dives import check_container

        media = ("Duration: 00:00:24.00, start: 0.000000, bitrate: 765 kb/s\n"
                 "  Stream #0:0: Video: h264 (High), yuv420p(tv, bt709), 1920x656, 60 fps, 60 tbr\n")
        check_container(media, 1440)
        check_container(media.replace("24.00", "06.00"), 360)
        for changed in (media.replace("24.00", "23.98"), media.replace("60 fps", "60.04 fps"),
                        media.replace("1920x656", "1920x650"), media.replace("bt709", "bt601"),
                        "Stream mapping:\n" + media):
            with self.assertRaises(ValueError):
                check_container(changed, 1440)

    def test_previous_project_matches_the_reference_and_is_copied(self):
        from capture_details import reference_source
        from capture_variants import stage
        from observatory_film import digest, project_inputs, read, write

        project = self.folder / "previous"
        (project / "assets").mkdir(parents=True)
        path = project / "assets" / "school.lua"
        path.write_text("-- early", encoding="utf8")
        write(project / "project.azureproject", dict(startupScene="assets:/ocean.azurelevel"))
        original = project_inputs(project)
        write(self.folder / "Observatory.json", {"sourceProject": original})
        root = reference_source(project, self.folder)
        with patch("capture_variants.reserve"):
            copy, verified = stage(self.folder, self.folder / "fresh", [1474], source_root=root)
        self.assertEqual(verified, original)
        self.assertEqual(project_inputs(project), original)
        self.assertEqual(read(copy / "project.azureproject")["startupScene"], LEVEL)
        self.assertEqual(digest(copy / "assets" / "school.lua"), digest(path))
        path.write_text("-- edited", encoding="utf8")
        with self.assertRaises(ValueError):
            reference_source(project, self.folder)
        with self.assertRaises(ValueError):
            reference_source(project, None)

    def test_plates_follow_the_measured_profile_at_all_distances(self):
        from observatory_review import verify_plates
        for extinction in ([.28, .1, .055], [.11, .064, .043]):
            samples = [dict(metres=d, error=0., linear=[math.exp(-d*k) for k in extinction])
                       for d in (2, 7, 15)]
            verify_plates(samples, extinction)
            for broken in (samples[1:], list(reversed(samples)),
                           [dict(samples[0], error=.02), *samples[1:]],
                           [dict(samples[0], linear=[0., 0., 1.]), *samples[1:]]):
                with self.assertRaises(ValueError):
                    verify_plates(broken, extinction)
            with self.assertRaises(ValueError):
                verify_plates(samples, [.22, .13, .08])

    def test_plates_reject_an_unrelated_picture(self):
        from observatory_review import verify_plate_image

        rgb = (214, 105, 235)
        image = Image.new("RGB", (32, 16), rgb)
        sample = dict(pixel=[6, 8], raw=list(rgb), linear=[((v/255.+.055)/1.055)**2.4 for v in rgb])
        verify_plate_image(image, [sample])
        for bad in (dict(sample, pixel=[0, 8]), dict(sample, pixel=[31, 5]),
                    dict(sample, raw=[0, 0, 0]), dict(sample, linear=[0., 0., 0.])):
            with self.assertRaises(ValueError):
                verify_plate_image(image, [bad])
        image.paste((50, 70, 110), (4, 6, 8, 10))
        with self.assertRaises(ValueError):
            verify_plate_image(image, [sample])

    def test_camera_eases_into_the_first_shot(self):
        from check_film import camera_acceleration

        views = [{"camera": [i/60., 2., 0.]} for i in range(120)]
        self.assertLess(camera_acceleration(views, 60), .0001)
        views[0] = views[1]
        with self.assertRaises(ValueError):
            camera_acceleration(views, 60)

    def test_crossing_and_sustained_view_of_the_arc(self):
        rows = [dict(camera=[0., y, 0.], target=[0., y+1., -.32], viewFovRadians=math.radians(91))
                for y in np.linspace(2., -9., 260)]
        timing = check_framing(rows, 1.333, 60)
        self.assertLessEqual(len(range(*timing["meanLevelBand"]))+1, 30)
        self.assertAlmostEqual(timing["criticalAngleDegrees"], 48.607, places=3)
        for bad in (rows[:49]+[rows[48]]*25+rows[49:],
                    rows[:80]+[rows[79]]*100+rows[80:],
                    rows[:-90]+[dict(rows[-90], target=[0., 0., -6.])]+rows[-89:],
                    [dict(row, viewFovRadians=math.radians(48)) for row in rows]):
            with self.assertRaises(ValueError):
                check_framing(bad, 1.333, 60)

    def test_sky_comparison_ignores_actual_links_but_detects_displaced_copies(self):
        from check_film import check_sky_residual

        mask = np.zeros((240, 400, 3), dtype=np.uint8)
        mask[16:224, 70:330, 1] = 255
        mask[92:211, 180:188] = 0
        sky = np.full_like(mask, 165)
        view = sky.copy()
        view[92:211, 180:188] = 35
        view[92:211, 188:192] = 90
        view[45:104, 20:26] = 55
        self.assertEqual(check_sky_residual(mask, view, sky)["largestPatch"], 0)
        with self.assertRaises(ValueError):
            check_sky_residual(mask, sky, sky)
        view[88:202, 145:150] = 69
        with self.assertRaises(ValueError):
            check_sky_residual(mask, view, sky)

    def test_window_needs_a_visible_light_difference_and_reflection_on_all_edges(self):
        y, x = np.ogrid[-45:45, -80:80]
        inside = x*x+y*y < 34*34
        mask = np.where(inside[:, :, None], [0, 230, 0], [230, 0, 0]).astype(np.uint8)
        image = np.where(inside[:, :, None], [155, 190, 215], [14, 48, 120]).astype(np.uint8)
        self.assertGreater(check_window(mask, image)["lumaDifference"], 60)
        with self.assertRaises(ValueError):
            check_window(mask, np.full_like(image, 180))
        fragmented = mask.copy()
        fragmented[:, 80] = [230, 0, 0]
        with self.assertRaises(ValueError):
            check_window(fragmented, image)
        mask[0, :] = [0, 230, 0]
        with self.assertRaises(ValueError):
            check_window(mask, image)

    def test_reject_script_failure_wrong_level_and_jumps(self):
        shot = Shot("small", "sample", 0, 4, 2, fps=60)
        rows = [dict(frame=i+1, levelReference=LEVEL, levelRevision=1, loading=False, loadError="",
                     scriptErrors=[], presentationErrors=[], camera=[i*.01, 0., 1.], target=[0., 0., 0.],
                     viewFovRadians=1., animations=self.poses(i)) for i in range(6)]
        report = dict(fixedSteps=5, scene="ocean-observatory", routeFrames=rows, activeScripts=2,
                      scriptErrors=[], presentationErrors=[], replayedActions=1, replayDelayedFrames=0,
                      sceneUpscaling=dict(path="native", enabled=False, scalePercent=100,
                                          renderWidth=1920, renderHeight=1080))
        self.assertEqual(trajectory(report, shot)["samples"], 4)
        for obj, field, value in ((report, "activeScripts", 1), (report, "activeScripts", 0),
                                   (report, "replayDelayedFrames", 1), (rows[2]["animations"][0], "time", .8),
                                  (report["sceneUpscaling"], "renderWidth", 960),
                                  (rows[0], "levelReference", "assets:/ocean.azurelevel"),
                                  (rows[-1], "scriptErrors", ["error"]), (rows[1], "loading", True),
                                  (rows[3], "levelRevision", 3), (rows[2], "frame", 0),
                                  (rows[4], "target", [float("nan"), 0., 0.]),
                                  (rows[3], "camera", [3., 1., 1.])):
            before = obj[field]
            obj[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                trajectory(report, shot)
            obj[field] = before


if __name__ == "__main__":
    unittest.main()
