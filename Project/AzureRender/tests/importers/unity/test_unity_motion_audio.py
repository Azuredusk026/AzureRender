"""Conditioned one-shots use emitter IDs, explicit switch destinations and model identities."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_motion_audio import volume_map, model_switch, drink_plan, handlers


MODELS = [dict(id=11, key="Plain", slot=4), dict(id=20, key="Premium", slot=4)]
SELECT = """
switch(_decorationService.CurrentDeviceModel.Value){
 case DecorationService.DecorationModelType.Premium: PlayPremium(); break;
 default: PlayPlain(); break;
}
void PlayPlain(){ Play(AmbientSeType.Click); }
void PlayPremium(){
 if(!IsPlaying(AmbientSeType.Key_1)&&!IsPlaying(AmbientSeType.Key_2)){
  Play(Random.Range(5,7) switch {5=>AmbientSeType.Key_1,6=>AmbientSeType.Key_2,_=>AmbientSeType.Key_1,});
 }
}
public void Stop(){Stop(AmbientSeType.Click);Stop(AmbientSeType.Key_1);Stop(AmbientSeType.Key_2);}
"""
SURFACE = """
public enum PutPlaceType { Desk=0, Other=1 }
return PutPlaceType.Desk;
switch(_decorationService.CurrentContainerModel.Value){
 case DecorationService.DecorationModelType.Plain: PutDown();break;
 case DecorationService.DecorationModelType.Premium: OnPad();break;
}
void PutDown(){Play(AmbientSeType.Click);}
void OnPad(){if(_putPlaceType==PutPlaceType.Desk){Play(AmbientSeType.Soft);}
 else{Play(AmbientSeType.Click);}}
"""
VOLUME = """
float GetVolume(AmbientSeType type){
 switch(type){case AmbientSeType.Click: case AmbientSeType.Soft: return PutVolume;
 default: return 1f;}}
"""
CUES = """
public void Sit(){
 AmbientSeType value=AmbientSeType.Couch;
 _ambientSeService.Play(new AmbientSeParam{AmbientSeSound=value, IsAllowsDuplicate=false,
 VolumeRate=_masterDataLoader.AmbientSEVolumeData.GetVolume(value)});
}
public void End(){AmbientSeType key=AmbientSeType.Couch; _ambientSeService.Stop(key);}
public void Cue(){PlayIceSound(AmbientSeType.Soft);}
"""


class InteractionAudioTests(unittest.TestCase):
    def test_grouped_master_volumes_and_source_fallback(self):
        self.assertEqual(volume_map(VOLUME, {"Click","Soft","Odd"}, {"Put": .4}),
                         {"Click": .4, "Soft": .4, "Odd": 1.})
        for bad in (VOLUME.replace("PutVolume","MissingVolume"), VOLUME.replace("Soft","Click"),
                    VOLUME.replace("return 1f", "return Compute()")):
            with self.assertRaises(ValueError):
                volume_map(bad, {"Click","Soft","Odd"}, {"Put": .4})

    def test_keyboard_model_and_non_overlapping_variations(self):
        rule = model_switch(SELECT, MODELS)
        self.assertEqual(rule["slot"], 4)
        self.assertEqual(rule["models"]["11"]["keys"], ["Click"])
        self.assertEqual(rule["models"]["20"]["keys"], ["Key_1", "Key_2"])
        self.assertEqual(set(rule["stop"]), {"Key_1", "Key_2", "Click"})
        for bad in (SELECT.replace("5,7", "5,9"), SELECT.replace("!IsPlaying", "IsPlaying"),
                    SELECT.replace("Stop(AmbientSeType.Key_1);", "")):
            with self.assertRaises(ValueError):
                model_switch(bad, MODELS)

    def test_cup_uses_event_text_and_fallback_place(self):
        rule = model_switch(SURFACE, MODELS)
        self.assertEqual(rule["models"]["20"], {"keys": ["Soft"], "otherwise": "Click", "place": "Desk"})
        self.assertEqual(rule["fallback"], "Desk")
        with self.assertRaises(ValueError):
            model_switch(SURFACE.replace("Premium", "Missing"), MODELS)

    def test_typed_service_play_stop_and_ice_guard(self):
        self.assertEqual(handlers(CUES), {"Sit": {"keys": ["Couch"]}, "End": {"stop": ["Couch"]},
                                         "Cue": {"keys": ["Soft"], "ice": True}})
        literal = CUES.replace("AmbientSeSound=value", "AmbientSeSound=AmbientSeType.Couch")
        self.assertEqual(handlers(literal), handlers(CUES))
        for bad in (CUES.replace("IsAllowsDuplicate=false", "IsAllowsDuplicate=true"),
                    literal.replace("AmbientSeSound=AmbientSeType.Couch", "AmbientSeSound=AmbientSeType.Bell")):
            with self.assertRaises(ValueError):
                handlers(bad)

    def test_unknown_temperature_policy_is_rejected(self):
        with self.assertRaises(ValueError):
            drink_plan("public bool ShouldPlayIceSound(){return true;}", {})
