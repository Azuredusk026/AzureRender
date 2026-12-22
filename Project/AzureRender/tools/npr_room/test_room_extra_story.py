"""Source-independent checks for purchase-linked chapters."""

from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

from . import room_extra_story as extra
from .room_graphics_live import materialize
from .room_main_story import REPLAY, BUTTON
from .room_picture_pack import TIMER


class ExtraTests(TestCase):
    def test_menu_preserves_existing_buttons_and_rejects_collisions(self):
        existing = REPLAY + "37"
        entry = {"runtime": {"input": {existing: []}}}
        html = BUTTON.format(existing)
        result, markup = extra.extend_log(entry, html)
        self.assertEqual(entry["runtime"]["input"], {existing: []})
        self.assertEqual(list(result["runtime"]["input"]), [REPLAY + str(n) for n in range(37, 41)])
        for key in result["runtime"]["input"]:
            self.assertEqual(markup.count(BUTTON.format(key)), 1)
        for profile, document in ((entry, html + html), (result, html), (entry, markup), (entry, "")):
            with self.assertRaises(ValueError):
                extra.extend_log(profile, document)

    def test_independent_requirements(self):
        for ledger, tables, explicit in ((True, False, True), (False, True, True), (True, True, 1),
                                         (True, True, "yes")):
            with self.assertRaises(ValueError):
                materialize(None, None, None, None, "task", main_source=Path("original"), interactive_tier=1,
                            environment_shop=ledger, script_tables=tables, extra_story=explicit)
        for receipt in (dict(extraVoices=[]), dict(environmentShop="a", scriptTables=True, extraVoices=[])):
            with self.assertRaises(ValueError):
                extra.verify(receipt, {})

    def test_no_implicit_completion_or_wrong_price_list(self):
        story = {"groups": [dict(Scenario="24", ID=k, ContentType="PurchaseEnvironment", Arg1=item,
                                 UnlockStoryEpisode="None") for k, item, *_ in extra.EPISODES]}
        with patch.object(extra, "compile_extra_chapters", return_value=([dict(commands=[])], [])):
            with self.assertRaises(ValueError):
                extra.prepare_chapters(story, {}, {}, {}, {})
            story["groups"].reverse()
            with self.assertRaises(ValueError):
                extra.prepare_chapters(story, {}, {}, {}, {})

    def test_modified_source_and_controller_rejected(self):
        with patch.object(extra, "local_input", side_effect=lambda root, name: root / name), \
                patch.object(extra, "checked", side_effect=ValueError("different source")) as checked:
            with self.assertRaisesRegex(ValueError, "different source"):
                extra.assemble(Path("original"), None, {}, {TIMER: ""}, {})
            checked.assert_called_once()
        with self.assertRaises(ValueError):
            extra.bind("function new_story_progress() end", [])
