"""Fast book and scene tests with synthetic project inputs. No original assets required."""

from copy import deepcopy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
import uuid

from tools.npr_room.room_desk_book import BUTTONS, FIELDS, LABELS, NODE, local_input, mount
from tools.npr_room.room_picture_cup import BASE, DESK, HELD, MAKER, MATERIAL, PLAIN, SLOT, cup_nodes
from tools.npr_room.room_picture_progress import LAST, compact_chapter, validate_ending
from tools.npr_room.room_picture_pack import GRAPH_FILES, TIMER, WEATHER, check_manifest
from tools.npr_room.room_picture_story import overlay_motion


class PictureBookTests(unittest.TestCase):
    def setUp(self):
        self.project = {"runtime": {"input": {"books-open": []}}}
        self.level = {"resources": [], "nodes": [{"id": "room-source-bears-book"}]}
        self.document = '#books-options button { min-width: 1vh; }data-action="book-layout-5">5</button></div></div>'
        self.script = """function new_room_book_menu(host, books, language, labels)
        local available = books:canChoose()
        if open then
            for i = 1, 5 do"""
        self.labels = {key: [key + str(i) for i in range(len(FIELDS))] for key in LABELS}

    def attach(self):
        return mount(self.project, self.level, self.document, self.script, self.labels)

    def test_mount_is_detached_and_rejects_duplicate(self):
        prior = deepcopy((self.project, self.level))
        project, level, doc, program = self.attach()
        self.assertEqual(prior, (self.project, self.level))
        self.assertEqual(level["nodes"][0], self.level["nodes"][0])
        self.assertEqual(level["nodes"][1]["id"], NODE)
        self.assertFalse(level["nodes"][1]["components"]["azure.renderable"]["data"]["visible"])
        self.assertEqual(level["resources"][0]["id"], NODE)
        for action in BUTTONS:
            self.assertEqual(project["runtime"]["input"][action], [])
            self.assertEqual(doc.count(f'data-action="{action}"'), 1)
            self.assertIn(f'host:pressed("{action}")', program)
        with self.assertRaises(ValueError):
            mount(project, level, doc, program, self.labels)

    def test_missing_dependencies_and_conflicting_inputs(self):
        for bad in ("locale", "actor", "anchor", "binding", "size"):
            self.setUp()
            if bad == "locale":
                self.labels["locked"].pop()
            elif bad == "actor":
                self.level["nodes"].clear()
            elif bad == "anchor":
                self.document *= 2
            elif bad == "binding":
                self.project["runtime"]["input"][BUTTONS[0]] = [12]
            else:
                self.script += "x" * 1024**2
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                self.attach()

    def test_local_media_cannot_escape_root(self):
        with TemporaryDirectory() as d:
            root = Path(d).resolve()
            (root / "clip").write_bytes(b"test")
            self.assertEqual(local_input(root, "clip"), root / "clip")
            for invalid in (root / "clip", "../clip", "x/../clip", "clip:alt", "", "."):
                with self.subTest(path=invalid), self.assertRaises(ValueError):
                    local_input(root, invalid)

    def test_motion_overlay_preserves_other_fields(self):
        base = dict(states=[1], branches=[2], signals=[3], timeline=[4], transitions=[5])
        variant = dict(base, alias="fixture")
        merged = dict(base, branches=[2, 3], signals=[3, 4])
        self.assertEqual(overlay_motion(variant, base, merged), dict(merged, alias="fixture"))
        for field in base:
            with self.subTest(field=field), self.assertRaises(ValueError):
                overlay_motion(dict(variant, **{field: []}), base, merged)

    def test_inventory_rejects_partial_content_and_corrupt_flags(self):
        base = {"scene", "ui"}
        tracks = {"assets/" + ("voice" if n else "music") + "/" + str(uuid.UUID(int=n+1)) + ".ogg"
                  for n in range(18)}
        edits = base | GRAPH_FILES | {TIMER, WEATHER} | tracks | {k + ".azmeta" for k in tracks}
        files = edits | {str(i) for i in range(3448 - len(edits))}
        check_manifest(base, list(edits), files, True)
        check_manifest(base, list(base), base, False)
        for bad in (False, 1, "true", None):
            with self.assertRaises(ValueError):
                check_manifest(base, list(edits), files, bad)
        for row in list(edits) + ["unexpected"]:
            with self.subTest(relative=row), self.assertRaises(ValueError):
                check_manifest(base, list(edits ^ {row}), files, True)
        with self.assertRaises(ValueError):
            check_manifest(base, list(edits) + [TIMER], files, True)
        with self.assertRaises(ValueError):
            check_manifest(base, list(edits), files - {WEATHER} | {"renamed"}, True)

    def test_ending_requires_complete_two_episode_inventory(self):
        base = {"scene", "settings"}
        tracks = {"assets/" + ("voice" if i else "music") + "/" + str(uuid.UUID(int=i+1)) + ".ogg"
                  for i in range(34)}
        edits = base | GRAPH_FILES | {TIMER, WEATHER} | tracks | {k + ".azmeta" for k in tracks}
        files = edits | {str(i) for i in range(3480 - len(edits))}
        check_manifest(base, list(edits), files, True, progression=True)
        for present, progress in ((True, False), (True, 1), (False, True), (None, True)):
            with self.assertRaises(ValueError):
                check_manifest(base, list(edits), files, present, progression=progress)
        for key in edits:
            with self.subTest(key=key), self.assertRaises(ValueError):
                check_manifest(base, list(edits - {key}), files, True, progression=True)

    def test_reuse_cup_geometry_without_mutating_the_scene(self):
        def node(key, material):
            state = {"azure.renderable": {"data": {"visible": key == DESK}}}
            if key == HELD:
                state["azure.animator"] = {"data": {"asset": "fixture-track"}}
            return dict(id=key, name="m_Cup", materialSlots={SLOT: material}, resourceId="original-" + key,
                        components=state)
        source = {"nodes": [node(HELD, MATERIAL), node(DESK, MATERIAL), node(MAKER, BASE)]}
        original = deepcopy(source)
        result = cup_nodes(source)
        self.assertEqual(source, original)
        by_id = {item["id"]: item for item in result["nodes"]}
        self.assertEqual(len(by_id), 5)
        for origin, extra in PLAIN.items():
            prior, clone = by_id[origin], by_id[extra]
            self.assertEqual(clone["materialSlots"], {SLOT: BASE})
            self.assertFalse(clone["components"]["azure.renderable"]["data"]["visible"])
            self.assertEqual(clone["resourceId"], prior["resourceId"])
            self.assertEqual(clone["components"].get("azure.animator"), prior["components"].get("azure.animator"))
        with self.assertRaises(ValueError):
            cup_nodes(result)
        for key in ("name", "materialSlots", "components"):
            variant = deepcopy(source)
            variant["nodes"][0][key] = {}
            with self.subTest(field=key), self.assertRaises(ValueError):
                cup_nodes(variant)

    def test_compact_dialogue_requires_identical_fields_and_quotes_values(self):
        repeated = {"command": "Text", "row": 1, "text": '" ) end() --'}
        chapter = {"episode": 2, "commands": [repeated, {"command": "Cue"}, dict(repeated, row=2)]}
        encoded = compact_chapter(chapter)
        self.assertEqual(encoded.count('["text"]='), 1)
        self.assertEqual(encoded.count('["command"]="Cue"'), 1)
        self.assertEqual(encoded.count(r'\" ) end() --'), 2)
        chapter["commands"][2].pop("row")
        with self.assertRaises(ValueError):
            compact_chapter(chapter)

    def test_ending_validation_rejects_missing_audio_and_wrong_cue(self):
        events = {
            2074: ("ChangeWindowView", ["Night", "1", "0", "0"]),
            2075: ("PlayBGM", ["Pieces of Memory", "0.7", "0", "0"]),
            2076: ("ChangeLayout", ["BearsRestaurantMugCup_1", "1", "0", "0"]),
            2080: ("ChangeMotion", ["0", "2", "0", "0"]),
            2081: ("ChangeMotion", ["0", "1", "0", "0"]),
        }
        translations = {str(i): "t" for i in range(7)}
        chapter = {"episode": 2, "group": LAST, "category": 51, "subtitle": translations, "commands": []}
        media, catalog, playback = [], {}, {}
        for row in range(2074, 2095):
            if row in events:
                command, args = events[row]
                chapter["commands"].append(dict(command=command, arguments=args, row=row))
                continue
            uid = uuid.UUID(int=row)
            digest = str(row).zfill(64)
            chapter["commands"].append(dict(command="Text", row=row, audioGuid=uid.hex, translations=translations))
            catalog[uid.hex] = dict(media=f"media/{digest}.ogg", sha256=digest)
            playback[digest + ".ogg"] = dict(channels=1, sampleRate=48000, frames=row)
            media.append(dict(asset=f"voice/{uid}.ogg", guid=uid.hex))
        self.assertEqual(len(validate_ending(chapter, media, catalog, playback)), 16)
        with self.assertRaises(ValueError):
            validate_ending(chapter, media[:-1], catalog, playback)
        chapter["commands"][2]["arguments"][1] = "0"
        with self.assertRaises(ValueError):
            validate_ending(chapter, media, catalog, playback)
