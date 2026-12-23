"""Optional short conversations use the authored selector and checked speech pack."""

from pathlib import Path
from unittest import TestCase
from unittest.mock import patch

from . import room_smalltalk as talk
from .room_graphics_live import materialize


class SmallTalkTests(TestCase):
    def test_requires_a_reference_clock_and_explicit_flag(self):
        for rest, enabled in ((False, True), (True, 1), (True, "yes")):
            with self.assertRaisesRegex(ValueError, "Small talk requires"):
                materialize(None, None, None, None, "test", interactive_tier=1, main_source=Path("original"),
                            script_tables=True, phase_voice=True, rest_voice=rest, small_talk=enabled)
        for manifest in (dict(smallTalkVoices=[]), dict(scriptTables=True, smallTalkVoices=[], restVoices=[])):
            with self.assertRaises(ValueError):
                talk.verify(manifest, {})

    def test_cat_ear_mesh_must_be_attached(self):
        node = dict(name="m_Headphone_cat", mesh=0)
        model = dict(nodes=[node], meshes=[dict(primitives=[{}])])
        talk.headphone_model(model)
        for nodes in ([], [node, node], [dict(node, mesh=-1)], [dict(node, mesh=False)], [dict(node, mesh=1)],
                      [dict(node, name="m_Headphone")]):
            with self.subTest(nodes=nodes), self.assertRaises(ValueError):
                talk.headphone_model(dict(model, nodes=nodes))
        with self.assertRaises(ValueError):
            talk.headphone_model(dict(model, meshes=[dict(primitives=[])]))

    def test_source_or_voice_layer_drift(self):
        with patch.object(talk, "local_input", side_effect=lambda root, name: root / name), \
                patch.object(talk, "checked", side_effect=ValueError("different source")) as check:
            with self.assertRaisesRegex(ValueError, "different source"):
                talk.chapter_data(Path("original"), None)
            check.assert_called_once()
        with self.assertRaises(ValueError):
            talk.bind("local joinedStoryMotions = {}", {"chapters": []})
        with self.assertRaisesRegex(ValueError, "motion"):
            talk.bind("local joinedStoryMotions = {}", {"chapters": [{"commands": [{"bodyMotion": 5}]}]})
