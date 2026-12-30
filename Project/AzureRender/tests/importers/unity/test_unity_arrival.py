"""Guard the first-run replay against drift between the package and the trusted implementation."""
from hashlib import sha256
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from arrival_evidence import Package, mounted_sources, node_inputs


class WindowStoryAccess(unittest.TestCase):
    def test_full_access_does_not_purchase_or_debit(self):
        from arrival_evidence import window_result

        row = dict(selected=2, purchases=0, debited=0, finished=3, restored=3, voices=9)
        self.assertEqual(window_result(row, 2, 3, 9, 0), row)
        for field in ("selected", "purchases", "debited", "finished", "restored", "voices"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                window_result({**row, field: row[field] + 1}, 2, 3, 9, 0)

    def test_normal_access_requires_purchases_and_the_exact_points(self):
        from arrival_evidence import window_result

        row = dict(selected=2, purchases=2, debited=170, finished=2, restored=2, voices=12)
        self.assertEqual(window_result(row, 2, 2, 12, 170), row)
        for invalid in (dict(purchases=0), dict(debited=169), dict(debited=0, purchases=0)):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                window_result({**row, **invalid}, 2, 2, 12, 170)
        with self.assertRaises(ValueError):
            window_result({**row, "voices": 0}, 2, 2, 0, 170)


class PublishedArrival(unittest.TestCase):
    def test_archived_receipt_binds_the_recording_and_original_slot(self):
        from arrival_evidence import recorded_save

        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            prefix = root / "review"
            path = root / "review-result-progress.json"
            path.write_bytes(b'{"payload":[3]}')
            expected = {"save-progress.json": sha256(path.read_bytes()).hexdigest()}
            self.assertEqual(recorded_save(prefix, "room", "progress", expected, path.name), [3])
            for other in ("other-result-progress.json", "../" + path.name, "", "review-result-alt.json"):
                with self.assertRaisesRegex(ValueError, "archive"):
                    recorded_save(prefix, "room", "progress", expected, other)
            path.write_bytes(b'{"payload":[4]}')
            with self.assertRaisesRegex(ValueError, "Unexpected test save"):
                recorded_save(prefix, "room", "progress", expected, path.name)

    def test_legacy_save_location_is_independent_of_archived_replays(self):
        from arrival_evidence import recorded_save

        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            folder = root / "captures" / ("project-" + b"room".hex())
            folder.mkdir(parents=True)
            path = folder / "save-progress.json"
            path.write_bytes(b'{"payload":[5]}')
            (root / "review-result-progress.json").write_bytes(b'{"payload":[7]}')
            expected = {path.name: sha256(path.read_bytes()).hexdigest()}
            self.assertEqual(recorded_save(root / "review", "room", "progress", expected), [5])
            with self.assertRaisesRegex(ValueError, "slot"):
                recorded_save(root / "review", "room", "../progress", expected)

    def test_refuses_unrecorded_or_changed_payloads_and_parent_paths(self):
        with tempfile.TemporaryDirectory() as name:
            assets = Path(name) / "assets"
            assets.mkdir()
            file = assets / "stub.lua"
            file.write_bytes(b"good")
            data = Package(assets, {"assets/stub.lua": sha256(b"good").hexdigest()})
            self.assertEqual(data.raw("assets:/stub.lua"), b"good")
            with self.assertRaisesRegex(ValueError, "reference"):
                data.raw("assets:/../assets/stub.lua")
            file.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "digest"):
                data.raw("assets:/stub.lua")
            with self.assertRaisesRegex(ValueError, "digest"):
                Package(assets, {}).raw("assets:/stub.lua")

    def test_snapshot_requires_native_manifest_and_unchanged_live_media(self):
        from arrival_evidence import read_snapshot
        import json
        import zipfile

        with tempfile.TemporaryDirectory() as name:
            assets = Path(name)
            archive = assets / "record.zip"
            outputs = {"assets/script.lua": sha256(b"first").hexdigest(), "assets/media.wav": sha256(b"a").hexdigest()}
            raw = json.dumps({"outputs": outputs}).encode()
            digest = sha256(raw).hexdigest()

            def write(script):
                with zipfile.ZipFile(archive, "w") as target:
                    target.writestr("project/unity-import.json", raw)
                    target.writestr("project/assets/script.lua", script)

            write(b"first")
            media = assets / "media.wav"
            media.write_bytes(b"a")
            (assets / "script.lua").write_bytes(b"later")
            package = Package(assets, outputs, read_snapshot(archive, digest))
            self.assertEqual(package.raw("assets:/script.lua"), b"first")
            self.assertEqual(package.raw("assets:/media.wav"), b"a")
            media.write_bytes(b"b")
            with self.assertRaisesRegex(ValueError, "digest"):
                package.raw("assets:/media.wav")
            with self.assertRaisesRegex(ValueError, "manifest"):
                read_snapshot(archive, "mismatch")
            write(b"modified")
            with self.assertRaisesRegex(ValueError, "payload"):
                read_snapshot(archive, digest)

    def test_entry_and_content_styles_are_resolved_from_mounted_document_in_order(self):
        from arrival_evidence import stylesheets
        with tempfile.TemporaryDirectory() as name:
            files = {"scene.rcss": b"#hero.invite{}", "overlay.rcss": b"#flow{}"}
            data = Package(Path(name), {"assets/" + k: sha256(v).hexdigest() for k, v in files.items()})
            for key, value in files.items():
                (Path(name) / key).write_bytes(value)
            markup = ('<rml><head><link type="text/rcss" href="scene.rcss"/>'
                      '<link type="text/rcss" href="overlay.rcss"/></head><body/></rml>')
            self.assertEqual(stylesheets(data, markup), "#hero.invite{}\n#flow{}")
            self.assertEqual(len(data.hashes), 2)
            for wrong in ("../scene.rcss", "overlay.rcss", "x.lua"):
                with self.assertRaises(ValueError):
                    stylesheets(data, markup.replace("scene.rcss", wrong))

    def test_even_a_manifest_matching_script_must_match_local_sources_in_order(self):
        local = {"assets:/host.lua": ("host",), "assets:/feature.lua": ("feature", "extra")}
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            for key in ("host", "feature", "extra"):
                (root / (key + ".lua")).write_bytes(("return '" + key + "'\r\n").encode())
            published = {"assets:/host.lua": b"return 'host'\n",
                         "assets:/feature.lua": b"return 'feature'\n\nreturn 'extra'\n"}
            script = mounted_sources(published.__getitem__, list(reversed(local)), root, local)
            self.assertLess(script.index("'extra'"), script.index("'host'"))
            with self.assertRaisesRegex(ValueError, "library"):
                mounted_sources(published.__getitem__, [*local, *local], root, local)
            with self.assertRaisesRegex(ValueError, "library"):
                mounted_sources(published.__getitem__, ["assets:/unknown.lua"], root, local)
            published["assets:/feature.lua"] = b"return 'extra'\n\nreturn 'feature'\n"
            with self.assertRaisesRegex(ValueError, "source"):
                mounted_sources(published.__getitem__, list(local), root, local)

    def test_component_projection_keeps_pose_and_rejects_ambiguous_owners(self):
        node = dict(id="root", components={
            "azure.transform": {"data": {"translation": [1, 2, 3], "rotation": [0, 0, 0, 1]}},
            "azure.script": {"data": {"enabled": True, "asset": "assets:/main.lua"}},
            "azure.audio-source": {"data": {"loop": False, "gain": .5}}
        })
        rows, host = node_inputs([node])
        self.assertEqual(host, node)
        self.assertEqual(rows["root"]["azure.transform"]["translation"], [1, 2, 3])
        self.assertFalse(rows["root"]["azure.audio-source"]["loop"])
        with self.assertRaisesRegex(ValueError, "node"):
            node_inputs([node, node])
        with self.assertRaisesRegex(ValueError, "owner"):
            node_inputs([node, dict(node, id="second")])

    def test_voice_must_stop_after_return_while_playlist_keeps_advancing(self):
        from arrival_evidence import observed_mix
        channels = {"voice": "speaker", "music": "record"}

        def channel(t):
            return {"playing": t > 0, "enabled": t > 0, "muted": False, "target": .2, "position": t}

        tracks = [dict(speaker=channel(v), record=channel(i+1)) for i, v in enumerate((.2, .1, 0))]
        self.assertEqual(observed_mix(channels, tracks)["music"], [1, 2, 3])
        tracks[-1]["speaker"] = channel(.3)
        with self.assertRaisesRegex(ValueError, "voice"):
            observed_mix(channels, tracks)
        tracks[-1]["speaker"] = channel(0)
        tracks[-1]["record"] = channel(1)
        with self.assertRaisesRegex(ValueError, "music"):
            observed_mix(channels, tracks)
        tracks[-1]["record"] = dict(channel(3), muted=True)
        with self.assertRaisesRegex(ValueError, "music"):
            observed_mix(channels, tracks)

    def test_rest_animation_must_return_and_advance(self):
        from arrival_evidence import observed_clips

        def frame(clip, t):
            return {"animations": [dict(node="body", clip=clip, samples=[dict(time=t, clip=clip)])]}

        observations = [frame(9, 0), frame(3, 1), frame(9, 1), frame(9, 2)]
        self.assertEqual(observed_clips("body", 9, observations), [9, 3, 9, 9])
        for index, replacement in ((1, frame(9, 1)), (2, frame(5, 1)), (3, frame(9, 1))):
            sample = observations.copy()
            sample[index] = replacement
            with self.assertRaisesRegex(ValueError, "animation"):
                observed_clips("body", 9, sample)

    def test_return_pose_uses_the_controller_offer_and_bound_graph(self):
        from arrival_evidence import arrival_pose

        actor = {"phases": {"rest": {"state": "open"}, "invite": {"state": "waiting"}}}
        graph = {"states": [dict(name="open", clip=19), dict(name="waiting", clip=7)]}
        master = {"chapters": [dict(id="first"), dict(id="next")]}
        self.assertEqual(arrival_pose(actor, graph, master, 0), (19, 19, None))
        self.assertEqual(arrival_pose(actor, graph, master, 2), (19, 7, "next"))
        for invalid in (-1, True, 3, 1.5):
            with self.assertRaises(ValueError):
                arrival_pose(actor, graph, master, invalid)
        del actor["phases"]["invite"]
        self.assertEqual(arrival_pose(actor, graph, master, 0), (19, 19, None))
        with self.assertRaises(ValueError):
            arrival_pose(actor, graph, master, 1)

    def test_offered_pose_must_match_both_moving_return_samples(self):
        from arrival_evidence import observed_clips

        def trace(clips, last=2):
            return [{"animations": [dict(node="role", clip=k, samples=[dict(clip=k, time=t)])]}
                    for k, t in zip(clips, (0, 1, 1, last))]

        expected = [19, 3, 7, 7]
        self.assertEqual(observed_clips("role", 19, trace(expected), returning=7), expected)
        with self.assertRaises(ValueError):
            observed_clips("role", 19, trace(expected))
        for wrong in ([19, 3, 19, 19], [19, 3, 7, 8], [19, 7, 7, 7], [7, 3, 7, 7]):
            with self.assertRaises(ValueError):
                observed_clips("role", 19, trace(wrong), returning=7)
        for end in (0, 1, float("nan")):
            with self.assertRaises(ValueError):
                observed_clips("role", 19, trace(expected, end), returning=7)
