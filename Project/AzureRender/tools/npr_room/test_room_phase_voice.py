"""Local fixtures for phase dialogue, authored animation clocks and voice pins."""

from copy import deepcopy
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch
import hashlib

from . import room_phase_voice as phase
from .room_graphics_live import materialize
from .room_main_story import voice_metadata
from .room_script_data import encode


def graph_fixture():
    states = [dict(name=name, clip=i, loop=False) for i, name in enumerate(("inhale", "start", "finish"))]
    timeline = [dict(afterSeconds=2.0, blendSeconds=.05, startSeconds=0., publishState=True,
                     **{"from": "start", "to": "finish"})]
    events = [dict(clip=i, duration=2., events=[dict(name="PlayPomodoroVoice", intParameter=1, seconds=cue,
                                                     source="test")]) for i, cue in enumerate((0., .5))]
    graph = dict(states=states, timeline=timeline, eventTracks=events)
    model = dict(animations=[dict(samplers=[dict(input=i)]) for i in range(3)],
                 accessors=[{"max": [2.]}, {"max": [2.]}, {"max": [3.25]}])
    return graph, model


class PhaseVoiceTests(TestCase):
    def test_native_timeline_joins_the_second_clip(self):
        graph, model = graph_fixture()
        self.assertEqual(phase.native_motion(graph, model, "start", "test", "finish"),
                         dict(state="start", seconds=5.25, cues={"1": .5}))
        self.assertEqual(phase.native_motion(graph, model, "inhale", "test")["cues"], {"1": 0.})
        for path, value in [("timeline", []), ("timeline", graph["timeline"] * 2),
                            ("states", graph["states"][:-1]), ("eventTracks", graph["eventTracks"] * 2)]:
            with self.subTest(path=path), self.assertRaises(ValueError):
                phase.native_motion(dict(graph, **{path: value}), model, "start", "test", "finish")
        for field, value in [("afterSeconds", 1.), ("blendSeconds", 0.), ("startSeconds", 1.),
                             ("publishState", False), ("to", "elsewhere")]:
            changed = deepcopy(graph)
            changed["timeline"][0][field] = value
            with self.assertRaises(ValueError):
                phase.native_motion(changed, model, "start", "test", "finish")
        with self.assertRaises(ValueError):
            phase.native_motion(graph, model, "start", "wrong", "finish")

    def test_cue_and_source_duration_must_agree(self):
        graph, model = graph_fixture()
        for field, value in [("seconds", -1.), ("seconds", 2.1), ("seconds", float("nan")),
                             ("name", "Other"), ("intParameter", 2)]:
            changed = deepcopy(graph)
            changed["eventTracks"][0]["events"][0][field] = value
            with self.assertRaises(ValueError):
                phase.native_motion(changed, model, "inhale", "test")
        graph["eventTracks"][0]["duration"] = 3.
        with self.assertRaises(ValueError):
            phase.native_motion(graph, model, "inhale", "test")

    def test_recording_identity_and_overrides(self):
        name = "assets/voice/00000000-1111-2222-3333-444444444444.ogg"
        meta = name + ".azmeta"
        pins = {name: "e" * 64, meta: hashlib.sha256(encode(voice_metadata(name))).hexdigest()}
        lock = hashlib.sha256((name + " " + pins[name]).encode("ascii")).hexdigest()
        with patch.object(phase, "EXTRA_COUNT", 1), patch.object(phase, "EXTRA_LOCK", lock):
            inv = dict(scriptTables=True, phaseVoices=[name], overrides=[name, meta, "base"])
            files = dict(pins, base="unchanged")
            reduced, rest = phase.verify(inv, files)
            self.assertEqual(reduced["overrides"], ["base"])
            self.assertEqual(rest, {"base": "unchanged"})
            self.assertEqual(len(files), 3)
            for edit in ({"phaseVoices": [name, name]}, {"phaseVoices": []}, {"scriptTables": False},
                         {"overrides": [name, "base"]}, {"overrides": [name, name, meta]}, {"phaseVoices": ["../x"]}):
                with self.assertRaises(ValueError):
                    phase.verify({**inv, **edit}, files)
            for asset in pins:
                with self.assertRaises(ValueError):
                    phase.verify(inv, {**files, asset: "f" * 64})

    def test_requires_a_private_data_backed_preview(self):
        for value in (True, 1, "yes"):
            with self.assertRaises(ValueError):
                materialize(None, None, None, None, "task", main_source=Path("edition"),
                            interactive_tier=1, phase_voice=value)

    def test_changed_controllers_are_rejected(self):
        with self.assertRaises(ValueError):
            phase.bind_voice("function new_room_voice(translate)\nreturn function() end\nend\n")

    def test_passive_captions_leave_button_centers_available(self):
        layout = "#timer-voice-caption {\n    bottom: 13.5vh; pointer-events: none; }\n"
        for name in ("room-voice-caption", "room-choice-caption", "timer-voice-caption"):
            layout += f'<div id="{name}" style="display: none;"></div>'
        result = phase.bind_captions(layout)
        self.assertEqual(result.count('role="status"'), 3)
        self.assertIn("#room-voice-caption, #room-choice-caption, #timer-voice-caption", result)
        self.assertIn("bottom: 13.5vh; pointer-events: none;", result)
        for source in (layout + layout, result, layout.replace("room-voice-caption", "other")):
            with self.assertRaises(ValueError):
                phase.bind_captions(source)
