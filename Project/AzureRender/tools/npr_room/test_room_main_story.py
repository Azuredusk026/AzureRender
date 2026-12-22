"""Exercise the optional main scenario using generated fixtures only."""

from copy import deepcopy
import hashlib
import json
from unittest import TestCase
from unittest.mock import patch
from uuid import UUID

from tools.npr_room.room_main_story import (BUTTON, LANGUAGES, REPLAY, SEQUENCE, TIMER,
                                            check_content, extend, strip_indentation, validate_chapters,
                                            voice_metadata)
from tools.npr_room.room_story_windows import CITY, PHASES, mount_windows, scope_city
from tools.npr_room.story_chapters import lua_value


def sample_chapters():
    chapters = []
    labels = {lang: f"line {lang}" for lang in LANGUAGES}
    for name, ep, level, row, count in SEQUENCE:
        commands = [{"command": "PlayBGM", "arguments": ["Nostalgia" if ep == 36 else "Spoon"]}]
        if ep != 33:
            commands.append({"command": "ChangeWindowView", "arguments": ["Night"]})
        while len(commands) < count:
            commands.append(dict(command="Text", sampleRate=48000, frames=800, voice="voice",
                                 translations=labels.copy()))
        for number, cmd in enumerate(commands, row):
            cmd["row"] = number
        chapters.append(dict(group=name, category=1, episode=ep, unlockLevel=level,
                             title=labels.copy(), subtitle=labels.copy(), commands=commands))
    return chapters


def inputs():
    keys = [REPLAY + str(i) for i in range(1, 35)]
    chapters = sample_chapters()
    route = [f"main_{i:02d}" for i in range(1, 34)] + [f"later_{i:02d}" for i in range(1, 4)]
    timer = """local opening_tracks = {}
room_main_groups = %s
        if type(saved) ~= "table" then saved = {1, {}, {}, {}} end
        if saved[1] ~= 1 then return nil end
        local played = {}
        if type(saved[2]) == "table" then
            for _, identity in ipairs(saved[2]) do
                if type(identity) == "string" then played[identity] = true end
            end
        end
    for _, group in ipairs(saved[2]) do
        if group == groups[episode + 1] then episode = episode + 1 end
    end
    local function showPage()
visible("replay-" .. index)
title("replay-" .. index)
pressed(prefix .. "replay-" .. index)
visible("replay-" .. replayEntries[row])
    end
""" % lua_value(route[:32])
    document = "\n".join(BUTTON.format(k) for k in keys)
    return dict(runtime=dict(input={name: [] for name in keys})), document, timer, chapters, route


class MainStoryTests(TestCase):
    def test_replay_order_preserves_prior_binding(self):
        args = inputs()
        before = deepcopy(args)
        project, ui, code = extend(*args)
        self.assertEqual(args, before)
        self.assertEqual(len(project["runtime"]["input"]), 37)
        self.assertLess(ui.index(REPLAY + "35"), ui.index(REPLAY + "34"))
        self.assertIn('index == 35 then return "replay-34"', code)
        self.assertIn('index == 34 then return "replay-35"', code)
        self.assertEqual(code.count("replayName("), 5)
        with self.assertRaises(ValueError):
            extend(project, ui, code, *args[3:])

    def test_reject_rebound_actions_and_wrong_edition(self):
        for field in ("binding", "tag", "group", "order", "cue", "translation", "frames", "level"):
            project, ui, code, chapters, order = inputs()
            if field == "binding":
                project["runtime"]["input"][REPLAY + "34"] = [19]
            elif field == "tag":
                ui += BUTTON.format(REPLAY + "37")
            elif field == "group":
                chapters[0]["category"] = 3
            elif field == "order":
                order.reverse()
            elif field == "cue":
                chapters[1]["commands"][1]["arguments"][0] = "Day"
            elif field == "translation":
                chapters[2]["commands"][3]["translations"].pop("Pt")
            elif field == "frames":
                chapters[1]["commands"][5]["frames"] = 0
            else:
                chapters[1]["unlockLevel"] -= 1
            with self.subTest(field=field), self.assertRaises(ValueError):
                extend(project, ui, code, chapters, order)

    def test_coverage_is_bound_to_command_rows(self):
        chapters = sample_chapters()
        validate_chapters(chapters)
        for i in range(3):
            bad = deepcopy(chapters)
            bad[i]["commands"][3]["row"] -= 1
            with self.assertRaises(ValueError):
                validate_chapters(bad)

    def test_whitespace_never_rewrites_string_content(self):
        text = '    local phrase = "  ab cd   "\n   -- note\n\n   return phrase\n'
        self.assertEqual(strip_indentation(text), 'local phrase = "  ab cd   "\n-- note\n\nreturn phrase\n')
        for raw in ('s = [==[a\n   b]==]', 's="a\\\n   b"', 's="a\\z\n   b"', '中' * 350000):
            with self.assertRaises(ValueError):
                strip_indentation(raw)

    def test_voice_and_sidecar_must_match_the_inventory(self):
        names = [f"assets/voice/{UUID(int=i)}.ogg" for i in range(38)]
        files = {name: "e" * 64 for name in names}
        lock = hashlib.sha256("\n".join(k + " " + files[k] for k in names).encode("ascii")).hexdigest()
        for name in names:
            blob = json.dumps(voice_metadata(name), separators=(",", ":")).encode("ascii")
            files[name + ".azmeta"] = hashlib.sha256(blob).hexdigest()
        inventory = dict(mainVoices=names, overrides=[TIMER, "project", *files])
        files.update({TIMER: "x", "project": "y", **{str(i): "x" for i in range(3410)}})
        with patch("tools.npr_room.room_main_story.VOICE_LOCK", lock):
            check_content({"project"}, inventory, files, False, False)
            windows = "assets/window-time.lua"
            files[windows] = files.pop("0")
            overlay = dict(inventory, storyWindows=True, overrides=[*inventory["overrides"], windows])
            check_content({"project"}, overlay, files, False, False)
            for broken in (dict(overlay, storyWindows=1), dict(inventory, storyWindows=True),
                           dict(overlay, storyWindows=False), dict(overlay, mainVoices=None)):
                with self.assertRaises(ValueError):
                    check_content({"project"}, broken, files, False, False)
            for name in (names[-1], names[3] + ".azmeta"):
                bad = {**files, name: "a" * 64}
                with self.assertRaises(ValueError):
                    check_content({"project"}, inventory, bad, False, False)
            for bad in (None, names[:-1], names[::-1], [names[1]] + names[1:], names[:-1] + ["../escape.ogg"]):
                with self.assertRaises(ValueError):
                    check_content({"project"}, dict(inventory, mainVoices=bad), files, False, False)

    def test_window_overlay_is_private_and_single_use(self):
        room = {"nodes": [{"id": name, "components": {"azure.renderable": {}}} for name in (*PHASES.values(), CITY)]}
        trial = deepcopy(room)
        timer = "function new_story_room(host, chapters)\nlocal effects = {...}\nend"
        weather = "local function window_sky() end\n    local desired = window_sky()"
        catalog = "\n".join("local " + s + " = {}" for s in
                            ("scenery_options", "source_window_rules", "sampledWindowTracks"))
        with patch("tools.npr_room.room_story_windows.AMBIENT_SHA", hashlib.sha256(catalog.encode()).hexdigest()):
            output, controller, sky = mount_windows(room, timer, weather, catalog)
            self.assertEqual(room, trial)
            self.assertEqual(len(output["nodes"]), 5)
            self.assertTrue(all(not node["components"]["azure.task-state"]["data"]["started"]
                                for node in output["nodes"]))
            self.assertIn("chapters == room_story_chapters", controller)
            self.assertIn("local cue = storyPhase()", sky)
            for args in ((output, timer, weather, catalog), (room, controller, weather, catalog),
                         (room, timer, sky, catalog), (room, timer, weather, catalog + " "),
                         (room, timer, weather + weather, catalog), (room, timer + "x" * 2**20, weather, catalog),
                         ({"nodes": room["nodes"][1:]}, timer, weather, catalog),
                         ({"nodes": room["nodes"][:-1]}, timer, weather, catalog),
                         ({"nodes": room["nodes"] * 2}, timer, weather, catalog)):
                with self.assertRaises(ValueError):
                    mount_windows(*args)

    def test_city_renderer_has_one_writer_during_a_story(self):
        program = f'''local city_window_node = "{CITY}"
local function sync_city_visibility()
    if cityWindow then
        local node = assert(self:find(city_window_node))
        node:set("azure.renderable", "visible", true)
    end
end'''
        amended = scope_city(program)
        self.assertLess(amended.index('node:get("azure.task-state"'), amended.index("node:set("))
        for altered in (amended, program + program, program.replace(CITY, "other"), program.replace("find", "look")):
            with self.assertRaises(ValueError):
                scope_city(altered)

    def test_legacy_bundles_do_not_require_an_export(self):
        check_content({"project"}, {"overrides": ["project"]}, {"project": "digest"}, False, False)
        with self.assertRaises(ValueError):
            check_content({"project"}, {"overrides": ["project", TIMER]}, {"project": "x", TIMER: "y"}, False, False)
