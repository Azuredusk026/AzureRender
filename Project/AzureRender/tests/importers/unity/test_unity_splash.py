"""Validate Canvas loading animation import, including step channels and missing mobile paths."""
from pathlib import Path
from types import SimpleNamespace as Obj
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


def curve(path, attr, a, b, tangent="0"):
    rows = [{"time": str(i), "value": str(value), "inSlope": tangent, "outSlope": tangent}
            for i, value in enumerate((a, b))]
    return {"path": path, "attribute": attr, "curve": {"m_Curve": rows}}


class Splash(unittest.TestCase):
    def test_interpolation_position_alpha_and_inactive_steps(self):
        from unity_splash import sample
        clip = dict(m_Name="pulse", m_SampleRate="4", m_AnimationClipSettings={"m_StopTime": "1"},
                    m_FloatCurves=[curve("lamp", "m_Color.a", 0, 1),
                                   curve("lamp", "m_AnchoredPosition.y", -10, 30),
                                   curve("lamp", "m_IsActive", 1, 0, "Infinity"),
                                   curve("remote", "m_IsActive", 1, 0)])
        targets = {"lamp": dict(id="load-2", position=[0, -10], scale=[1, 1], alpha=1)}
        meta, css = sample(clip, "loop", targets, lambda n: f"{n:.1f}px")
        self.assertEqual(meta["frames"], 4)
        self.assertEqual(meta["unused"], ["remote"])
        self.assertIn("opacity:0.5", css[2])
        self.assertIn("translateY(-20.0px)", css[2])
        self.assertIn("opacity:0;", css[4])
        for attribute in ["m_Unexpected", "m_Color.a"]:
            clip["m_FloatCurves"].append(curve("lamp", attribute, 1, 1))
            with self.assertRaises(ValueError):
                sample(clip, "loop", targets, str)
            clip["m_FloatCurves"].pop()
        clip["m_AnimationClipSettings"]["m_StopTime"] = "1000"
        with self.assertRaises(ValueError):
            sample(clip, "loop", targets, str)

    def test_animator_requires_one_exact_motion_per_referenced_trigger(self):
        from unity_splash import motion_map
        conditions = [{"m_ConditionMode": "1", "m_ConditionEvent": "Replay"}]
        docs = {"10": Obj(kind="AnimatorStateTransition", data={"m_Conditions": conditions,
                                                              "m_DstState": {"fileID": "20"}}),
                "20": Obj(kind="AnimatorState", data={"m_Motion": {"guid": "guide", "fileID": "74"}})}
        self.assertEqual(motion_map(docs, {"loop": "Replay"})["loop"]["guid"], "guide")
        with self.assertRaises(ValueError):
            motion_map(docs, {"loop": "Unknown"})
        docs["11"] = docs["10"]
        with self.assertRaises(ValueError):
            motion_map(docs, {"loop": "Replay"})

    def test_only_named_backdrop_may_be_opaque_without_texture(self):
        from unity_splash import graphic
        part = {"m_Color": {"r": 1, "g": .5, "b": 0, "a": .25}, "m_Sprite": {"fileID": 0}}
        self.assertEqual(graphic(part, "shade", "shade", None), ("", "background-color:#ff8000ff;", .25))
        with self.assertRaises(ValueError):
            graphic(part, "other", "shade", None)
        part["m_Sprite"] = {"fileID": 80}
        with self.assertRaises(ValueError):
            graphic(part, "other", "shade", lambda _: None)
        markup, style, alpha = graphic(part, "other", "shade", lambda _: "abc.png")
        self.assertIn('src="abc.png"', markup)
        self.assertNotIn("background", style)
        self.assertEqual(alpha, .25)
