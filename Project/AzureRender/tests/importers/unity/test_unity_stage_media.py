"""Source-derived story projection and sound cues."""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace as Obj

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))


class StageMedia(unittest.TestCase):
    def test_camera_uses_desktop_script_motion_sound_and_camera_target(self):
        from unity_stage_media import camera_actions
        code = """
        // _heroineService.ChangeHeroineAnimationImmediately(998);
        void Start() {
            _heroineService.ChangeHeroineAnimationImmediately(72);
            _roomCameraManager.ChangeCameraTransform(2);
            _systemSeService.PlayChime();
        }
        void Stop() { _systemSeService.Stop(SystemSeType.Chime); }
        """
        manager = """
        private int StartCameraAnimHash = Animator.StringToHash("Open");
        void Setup(){if(DevicePlatform.Steam.IsPC()){_usedStartCameraAnimHash=StartCameraAnimHash;}}
        """
        self.assertEqual(camera_actions(code, manager, [{"key": "Chime", "asset": "sound"}]),
                         ("Open", 2, 72, "Chime"))
        for actions, sources in [(code, []), (code.replace("PlayChime", "PlayDoor"), [{"key": "Chime"}]),
                                  (code+code, [{"key": "Chime", "asset": "sound"}])]:
            with self.assertRaises(ValueError):
                camera_actions(actions, manager, sources)

    def test_owner_must_be_a_descendant_of_the_animator(self):
        from unity_stage_media import camera_path
        def row(kind, **props):
            return Obj(kind=kind, data=props)
        def ref(x):
            return {"fileID": x}
        docs = {"1": row("GameObject", m_Name="Rig"), "2": row("GameObject", m_Name="Head"),
                "3": row("GameObject", m_Name="Front"),
                "4": row("Transform", m_GameObject=ref("1"), m_Father=ref("0")),
                "5": row("Transform", m_GameObject=ref("2"), m_Father=ref("4")),
                "6": row("Transform", m_GameObject=ref("3"), m_Father=ref("5"))}
        self.assertEqual(camera_path(docs, "1", "3"), ("node-6", "Head/Front"))
        docs["5"].data["m_Father"] = ref("6")
        with self.assertRaises(ValueError):
            camera_path(docs, "1", "3")
        docs["5"].data["m_Father"] = ref("0")
        with self.assertRaises(ValueError):
            camera_path(docs, "1", "3")

    def test_sharing_clips_follow_unconditional_entry_and_source_exit(self):
        from unity_stage_media import sharing_states
        def state(label, key):
            return Obj(kind="AnimatorState", data=dict(m_Name=label, m_Transitions=[dict(fileID=key)]))
        docs = {"1": state("Reveal", "2"), "2": Obj(kind="AnimatorStateTransition",
                data=dict(m_DstState=dict(fileID="3"), m_Conditions=[])), "3": state("Wait", "4"),
                "4": Obj(kind="AnimatorStateTransition", data=dict(m_DstState=dict(fileID="5"),
                    m_Conditions=[dict(m_ConditionMode="2", m_ConditionEvent="On")])), "5": state("Hide", "6")}
        script = ('const string StartAnimName = "Reveal"; const string EndAnimName="Hide"; '
                  'const string AnimActiveBoolName="On";')
        self.assertEqual(sharing_states(docs, script), {"enter": "Reveal", "loop": "Wait", "leave": "Hide"})
        docs["4"].data["m_Conditions"][0]["m_ConditionMode"] = "1"
        with self.assertRaises(ValueError):
            sharing_states(docs, script)

    def test_weight_track_retains_step_tangents_and_rejects_loops(self):
        from unity_stage_media import weight_track
        channel = {"m_Curve": [dict(time="0", value="0.3", inSlope="0", outSlope="-Infinity"),
                               dict(time="1", value="0", inSlope="1.25", outSlope="0")]}
        clip = dict(m_FloatCurves=[dict(path="", attribute="weight", classID=114, script={"fileID": "99"},
                                        curve=channel)],
                    m_AnimationClipSettings=dict(m_StopTime=1, m_LoopTime=0))
        result = weight_track(clip, {"fileID": "99"})
        self.assertTrue(result["keys"][0]["step"])
        self.assertEqual(result["keys"][1]["incoming"], 1.25)
        self.assertEqual(result["keys"][0]["value"], .3)
        with self.assertRaises(ValueError):
            weight_track(clip, {"fileID": "8"})
        clip["m_AnimationClipSettings"]["m_LoopTime"] = 1
        with self.assertRaises(ValueError):
            weight_track(clip, {"fileID": "99"})
