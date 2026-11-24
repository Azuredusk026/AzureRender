"""Confirm source chapter order, progression boundaries and replay control registration."""
import unittest
from xml.etree import ElementTree as ET
from tools.npr_room import build_story_room, story_chapters


class MainChapterTests(unittest.TestCase):
    def test_selects_contiguous_main_episodes_in_unlock_order(self):
        groups = [{"Scenario": "1", "ID": f"main_{i:02}", "EpisodeNumber": str(i)} for i in (3, 1, 2)]
        self.assertEqual(story_chapters.main_chapters(groups, 3),
                         ["tutorial_01", "main_01", "main_02", "main_03"])
        with self.assertRaises(ValueError):
            story_chapters.main_chapters(groups, 4)

    def test_each_chapter_has_a_clickable_registered_replay(self):
        base = "<rml><head><style></style></head><body></body></rml>"
        root = ET.fromstring(build_story_room.markup(base, 6))
        buttons = [node for node in root.iter("button") if node.get("id", "").startswith("opening-story-replay-")]
        self.assertEqual(len(buttons), 6)
        for i, button in enumerate(buttons, 1):
            action = f"opening-story-replay-{i}"
            self.assertEqual(button.get("id"), action)
            self.assertEqual(button.get("data-action"), action)
            self.assertIn(action, build_story_room.actions(6))
