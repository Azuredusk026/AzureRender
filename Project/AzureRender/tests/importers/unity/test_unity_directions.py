"""Playback must use serialized overlay references and authored timing."""
import sys
from pathlib import Path
from types import SimpleNamespace as Obj
import unittest

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))


class CueImport(unittest.TestCase):
    def test_only_executable_focus_calls_and_shared_switch_cases(self):
        from unity_directions import focus_timings
        reader = """// _tutorialService.FocusMap(42);
                    case CommandType.TutorialFocusMap:
                    await _tutorialService.FocusMap(2.5f).End();
                    case CommandType.TutorialFocusTag:
                    await _tutorialService.FocusTag(1f).End();"""
        motion = """void Activate(FocusType focusType) {
          float duration2=1.75f;
          switch (focusType) { case FocusType.Tag: case FocusType.Map: duration=1.25f; break; }
          _focusImage.transform.DOLocalRotate(new Vector3(0f, 0f, -180f), duration, RotateMode.FastBeyond360);
          Vector3 endValue = _localScale * 1.2f;
          _focusImage.transform.DOScale(endValue, duration2).SetLoops(-1, LoopType.Yoyo);
        }"""
        values = focus_timings(reader, motion)
        self.assertEqual(set(values), {"TutorialFocusTag", "TutorialFocusMap"})
        self.assertEqual(values["TutorialFocusMap"], dict(seconds=2.5, turn=1.25, angle=180, pulse=1.75, peak=1.2))
        self.assertEqual(values["TutorialFocusTag"]["seconds"], 1)
        for bad in (reader+reader, reader.replace("2.5f", "0"), reader.replace("FocusTag(1f)", "FocusMap(1f)")):
            with self.assertRaises(ValueError):
                focus_timings(bad, motion)
        with self.assertRaises(ValueError):
            focus_timings(reader, motion.replace("1.25f", "0"))

    def test_projection_uses_parent_scale_and_arranged_rectangle(self):
        from unity_ui_layout import CanvasLayout
        from unity_directions import screen_box
        layout = CanvasLayout([], {"canvas": "root"})
        layout.extent = [1000., 500.]
        layout.positions["tile"] = (10, 5, 40, 30)
        center = dict(x=".5", y=".5")
        trans = {
            "1": Obj(data=dict(m_GameObject={"fileID": "root"})),
            "2": Obj(data=dict(m_GameObject={"fileID": "tile"}, m_Father={"fileID": "1"},
                               m_LocalScale=dict(x=2, y=2))),
            "3": Obj(data=dict(m_GameObject={"fileID": "circle"}, m_Father={"fileID": "2"},
                               m_AnchorMin=center, m_AnchorMax=center, m_SizeDelta=dict(x=10,y=10))),
        }
        self.assertEqual(screen_box(layout, trans, "3"), (20, 10, 20, 20))
        trans["2"].data["m_Father"]["fileID"] = "3"
        with self.assertRaisesRegex(ValueError, "cycle"):
            screen_box(layout, trans, "3")

    def test_mask_retains_authored_alpha_and_tracks_the_live_widget(self):
        from unity_ui_sprites import render_patches
        source = Image.new("RGBA", (8, 8), (20, 40, 55, 255))
        source.paste((20, 40, 55, 0), (5, 1, 7, 3))
        source.putpixel((5, 1), (20, 40, 55, 90))
        data = {"m_Border": dict.fromkeys("xyzw", 4)}
        patch = ("sliced", 60, 50, True, 100)
        raw = render_patches(source, data, patch)
        self.assertEqual(raw.getpixel((58, 2))[3], 0)
        bound = render_patches(source, data, patch + ((48, 30),))
        self.assertEqual(bound.getpixel((47, 29))[3], 90)
        self.assertEqual(bound.getpixel((48, 30))[3], 0)
        self.assertEqual(bound.getpixel((58, 2)), (20, 40, 55, 255))
        self.assertEqual(bound.getchannel("A").histogram(), raw.getchannel("A").histogram())
        bad = Image.new("RGBA", (8, 8), (20, 40, 55, 255))
        with self.assertRaisesRegex(ValueError, "aperture"):
            render_patches(bad, data, patch + ((40, 20),))

    def test_credits_preserve_order_and_serialized_durations(self):
        from unity_credits import credit_sequence
        fields = dict(_creditsCanvasGroups=[{"fileID":"8"}, {"fileID":"7"}], FadeInSeconds=1,
                      ShowSeconds="3.5", FadeOutSeconds=2, DelayNextCreditSeconds="0.5")
        docs = {"7": Obj(kind="CanvasGroup", data={"m_GameObject":{"fileID":"first"}}),
                "8": Obj(kind="CanvasGroup", data={"m_GameObject":{"fileID":"second"}})}
        plan, owners = credit_sequence(docs, fields)
        self.assertEqual(owners, ["second","first"])
        self.assertEqual(plan["period"], 7)
        self.assertEqual(plan["pages"], 2)
        for changes in ({"ShowSeconds":"nan"}, {"FadeInSeconds":-1}, {"_creditsCanvasGroups":[]},
                        {"_creditsCanvasGroups":[{"fileID":"7"}]*2}, {"_creditsCanvasGroups":[{"fileID":"9"}]}):
            with self.assertRaises(ValueError):
                credit_sequence(docs, dict(fields, **changes))
