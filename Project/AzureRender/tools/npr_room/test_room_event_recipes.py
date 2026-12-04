"""Independent checks for direct source recipes and bone-mounted props."""

import copy
from types import SimpleNamespace
import unittest

import numpy as np

from tools.npr_room.room_event_recipes import chair_targets, sound_definition
from tools.npr_room.room_held_props import skin_held_prop


class SourceRecipeTests(unittest.TestCase):
    def test_trigger_guard_and_authored_exit(self):
        condition=lambda name:[{"m_ConditionEvent":name,"m_ConditionMode":1}]
        transition=lambda name,to,has_exit=0:{
            "m_Conditions":condition(name) if name else [],"m_DstState":{"fileID":to},
            "m_HasExitTime":has_exit,"m_ExitTime":1,"m_TransitionDuration":0,"m_TransitionOffset":0}
        records={
            1:(1102,{"m_Name":"start","m_Transitions":[{"fileID":13}]}),
            2:(1102,{"m_Name":"ready","m_Transitions":[{"fileID":12}]}),
            3:(1102,{"m_Name":"finish","m_Transitions":[]}),
            11:(1101,transition("First",1)),12:(1101,transition("Second",3)),
            13:(1101,transition(None,2,1)),
            22:(1107,{"m_AnyStateTransitions":[{"fileID":11}]}),
        }
        controller=SimpleNamespace(documents={i:(kind,) for i,(kind,_) in records.items()},
                                   read=lambda identity:records[identity][1])
        script=("public void Begin() {ChangeChairAnimation(ChairAnimationType.First);}\n"
                "public void Finish() {ChangeChairAnimation(ChairAnimationType.Second);}")
        cues,states,exits=chair_targets(controller,script,("Begin","Finish"))
        self.assertEqual(cues["Begin"]["state"],"start")
        self.assertEqual(cues["Finish"]["from"],"ready")
        self.assertEqual(cues["Finish"]["state"],"finish")
        self.assertEqual(set(states),{"start","ready","finish"})
        self.assertEqual(exits,{"start":{"to":"ready","exitFraction":1}})

    def test_audio_requires_the_source_playback_context(self):
        play=("_ambientSeService.Play(new AmbientSeParam { AmbientSeSound=AmbientSeType.Pen, "
              "IsAllowsDuplicate = false, VolumeRate = source.GetVolume(AmbientSeType.Pen) });")
        self.assertEqual(sound_definition(play),("Pen","start"))
        self.assertEqual(sound_definition("_ambientSeService.Stop(AmbientSeType.Pen);"),("Pen","stop"))
        self.assertEqual(sound_definition("AmbientSeType a = AmbientSeType.Pen; _ambientSeService.Stop(a);"),("Pen","stop"))
        self.assertIsNone(sound_definition("if (selected) {" + play + "}"))
        self.assertIsNone(sound_definition(play.replace("false","true")))

    def test_prop_keeps_its_geometry_and_uses_one_animated_joint(self):
        geometry=np.asarray([[0,0,0],[1,0,0],[0,1,0]],dtype="<f4").tobytes()
        mesh={"buffers":[{"byteLength":36}],"bufferViews":[{"buffer":0,"byteLength":36}],
              "accessors":[{"bufferView":0,"count":3,"componentType":5126,"type":"VEC3"}],
              "nodes":[{"name":"root","mesh":0}],"scenes":[{"nodes":[0]}],
              "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}]}
        actor={"nodes":[{"name":"actor","children":[1],"mesh":0,"skin":0},{"name":"Wrist"}],"scenes":[{"nodes":[0]}],
               "bufferViews":[{"buffer":0,"byteLength":32,"byteOffset":0}],
               "accessors":[{"bufferView":0,"count":2,"componentType":5126,"type":"SCALAR"},
                            {"bufferView":0,"byteOffset":8,"count":2,"componentType":5126,"type":"VEC3"}],
               "animations":[{"name":"move","samplers":[{"input":0,"output":1}],
                              "channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}]}
        actor_data=np.asarray([0,1,0,0,0,2,0,0],dtype="<f4").tobytes()
        original=copy.deepcopy(actor)
        mount=np.eye(4)
        mount[:3,3]=(.06,-.01,.04)
        result,data=skin_held_prop(actor,actor_data,mesh,geometry,"Wrist",mount)
        self.assertEqual(actor,original)
        self.assertEqual(result["skins"][0]["joints"],[1])
        self.assertEqual(result["animations"][0]["channels"],actor["animations"][0]["channels"])
        self.assertEqual(data[:len(geometry)],geometry)
        self.assertEqual(mesh["meshes"][0]["primitives"][0]["attributes"],{"POSITION":0})
        index=result["skins"][0]["inverseBindMatrices"]
        offset=result["bufferViews"][result["accessors"][index]["bufferView"]]["byteOffset"]
        np.testing.assert_allclose(np.frombuffer(data,dtype="<f4",count=16,offset=offset).reshape(4,4,order="F"),mount)


if __name__=="__main__":
    unittest.main()
