"""Portable contracts for the room's optional monologue pack."""

import hashlib
from copy import deepcopy
from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

from . import room_rest_voice as rest
from .room_graphics_live import materialize
from .room_main_story import voice_metadata
from .room_phase_voice import attach_pack, verify_pack
from .room_script_data import LIBRARY, encode


def fixture():
    first, held, end, neutral = rest.HANDS
    states = [dict(name=name, clip=i, loop=False) for i, name in enumerate(rest.HANDS)]
    enter = dict(to=held, afterSeconds=1.5, startSeconds=0., blendSeconds=.25, publishState=True)
    enter["from"] = first

    def branch(origin, target, wait, blend):
        return {"from": origin, "to": target, "afterSeconds": wait, "startSeconds": 0., "blendSeconds": blend,
                "once": False, "signals": ["story-motion-0"]}

    cue = dict(name="PlayPomodoroVoice", seconds=.8, intParameter=1, source="186b7eb438f5ee5429d50c647c6e299e")
    graph = dict(states=states, timeline=[enter], eventTracks=[dict(clip=0, duration=2., events=[cue])],
                 branches=[branch(held, end, 0., .25), branch(end, neutral, 1.3, .05)])
    model = dict(animations=[dict(name="anim_story_base001_sub_presshands_" + key, samplers=[dict(input=i)])
                             for i, key in enumerate(("start", "loop", "end"))],
                 accessors=[dict(max=[n]) for n in (2., 2.5, 1.5)])
    return graph, model


class RestVoiceTests(TestCase):
    def test_requires_timed_dialogue(self):
        for value in (True, 1, "yes"):
            with self.assertRaises(ValueError):
                materialize(None, None, None, None, "task", main_source=Path("edition"), script_tables=True,
                            interactive_tier=1, rest_voice=value)
        with self.assertRaises(ValueError):
            rest.verify({"scriptTables": True, "restVoices": []}, {})

    def test_hand_route(self):
        graph, model = fixture()
        self.assertEqual(rest.hands(graph, model),
                         dict(state=rest.HANDS[0], seconds=4., cues={"1": .8},
                              releaseSignal="story-motion-0", releaseSeconds=1.35))
        for key, index, mutation in (("states", 1, {"clip": -1}), ("states", 2, {"loop": True}),
                                     ("branches", 0, {"startSeconds": 2}), ("branches", 0, {"signals": []}),
                                     ("timeline", 0, {"to": rest.HANDS[2]}), ("branches", 1, {"afterSeconds": 2.}),
                                     ("eventTracks", 0, {"duration": 1.9}), ("eventTracks", 0, {"events": []})):
            edited = deepcopy(graph)
            edited[key][index].update(mutation)
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                rest.hands(edited, model)
        for key in ("timeline", "eventTracks", "branches", "states"):
            with self.assertRaises(ValueError):
                rest.hands(dict(graph, **{key: graph[key] * 2}), model)
        for mutation in ({"source": "another"}, {"seconds": 1.6}, {"intParameter": 2}):
            edited = deepcopy(graph)
            edited["eventTracks"][0]["events"][0].update(mutation)
            with self.assertRaises(ValueError):
                rest.hands(edited, model)
        for mutation in ({"name": "wrong"}, {"samplers": []}, {"samplers": [{"input": -1}]}):
            edited = deepcopy(model)
            edited["animations"][1].update(mutation)
            with self.assertRaises(ValueError):
                rest.hands(graph, edited)
        model["accessors"][1]["max"] = [float("nan")]
        with self.assertRaises(ValueError):
            rest.hands(graph, model)

    def test_speech_and_face(self):
        row = dict(asset="voice/test.ogg", frames=48000, sampleRate=48000, translations=dict.fromkeys(rest.FIELDS, "a"),
                   bodyMotion=-1, faceMotion=0, moveMouth=False, delay=0., hold=1.)
        self.assertEqual(rest.make_row(row), ["assets:/voice/test.ogg", ["a"] * 7, 1., 0., 1., 0, False])
        timed = dict(row, bodyMotion=3, animationCue=1, speakBeforeMotion=False)
        self.assertEqual(rest.make_row(timed)["animationCue"], 1)
        for override in ({"faceMotion": 20}, {"faceMotion": True}, {"moveMouth": 1}, {"translations": {}},
                         {"sampleRate": 0}, {"frames": 0}, {"delay": -1}, {"bodyMotion": 3}):
            with self.assertRaises(ValueError):
                rest.make_row(dict(row, **override))
        for override in ({"bodyMotion": -1}, {"speakBeforeMotion": 1}, {"animationCue": 0}):
            with self.assertRaises(ValueError):
                rest.make_row(dict(timed, **override))

    def test_duplicate_binding(self):
        entry = {"runtime": {"input": {}}}
        html = '<head></head><div id="settings-general">\n<span class="settings-heading" id="settings-general-heading"></span>'
        edited, result = rest.settings(entry, html)
        self.assertFalse(entry["runtime"]["input"])
        self.assertEqual(edited["runtime"]["input"][rest.SWITCH], [])
        self.assertIn('data-action="self-talk-filter"', result)
        for source, layout in ((edited, html), (entry, result), (entry, html + html)):
            with self.assertRaises(ValueError):
                rest.settings(source, layout)
        with self.assertRaises(ValueError):
            rest.bind("local story_face_tracks = {}\n")

    def test_media_identity_across_packs(self):
        key = "assets/voice/00000000-1111-2222-3333-444444444444.ogg"
        meta = key + ".azmeta"
        pin = "2" * 64
        mounted = {key: pin}
        content = {LIBRARY: {}, rest.TIMER: "return", meta: voice_metadata(key)}
        empty = hashlib.sha256(b"").hexdigest()
        self.assertEqual(attach_pack(None, {}, content, mounted, mounted, 0, empty), (content, {}))
        for sidecar, digest in ((content[meta], "3" * 64), (dict(content[meta], id="wrong"), pin)):
            with self.assertRaises(ValueError):
                attach_pack(None, {}, {**content, meta: sidecar}, mounted, {key: digest}, 0, empty)
        names = dict(scriptTables=True, phaseVoices=[], restVoices=[key], overrides=[key, meta])
        files = {key: pin, meta: hashlib.sha256(encode(content[meta])).hexdigest()}
        lock = hashlib.sha256((key + " " + pin).encode("ascii")).hexdigest()
        self.assertEqual(verify_pack(names, files, "restVoices", 1, lock)[1], {})
        for path in files:
            with self.assertRaises(ValueError):
                verify_pack(names, {**files, path: "a" * 64}, "restVoices", 1, lock)

    def test_original_graph_is_pinned(self):
        with patch.object(rest, "local_input", side_effect=lambda root, name: root / name), \
                patch.object(rest, "checked", side_effect=ValueError("changed")) as checked:
            with self.assertRaisesRegex(ValueError, "changed"):
                rest.assemble(None, Path("original"), {}, {}, {})
            checked.assert_called_once_with(Path("original/source-lock/animation-graph.json"), rest.GRAPH_PIN)
