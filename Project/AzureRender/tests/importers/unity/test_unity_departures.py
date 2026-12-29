"""Source-side schedule bounds, dispatch and chapter guards."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_departures import settings, chance, options, residence, voice_group, sounds


TYPES = """
    public float Day=5f; public float Peak=20f;
    public int Weight=1; public int Premium=6;
    public float Lo=8f; public float Hi=15f; public float Early=2f; public float Other=5f;
    private bool IsNoonProbabilityTime(DateTime dateTime){
        int h=dateTime.Hour; if(h>=11){return h<16;} return false;
    }
    public float GetChance(){
        if(!IsNoonProbabilityTime(DateTime.Now)){return Day;}return Peak;
    }
"""
FIELDS = dict(Day="7.5", Peak="75", Weight="2", Premium="9", Lo="8", Hi="28", Early="3", Other="9")
LOTTERY = """
    void LotteryTakeSnack(){
        if(!Lotteriea.True(p.GetChance(),RandomType.Percent)){_takeSnackType=Food.None; return;}
        WeightProxyStruct<Food> a=new WeightProxyStruct<Food>(Food.Pie,p.Weight);
        int n=((SaveDataManager.Instance.CollaborationSaveData.MarketData.LastReadEpisodeNumber>=2)?p.Premium:0);
        WeightProxyStruct<Food> b=new WeightProxyStruct<Food>(Food.Truffle,n);
        Span<WeightProxyStruct<Food>> s=stackalloc WeightProxyStruct<Food>[2]{a,b};
        _takeSnackType=Lotteriea.WeightLottery(s.AsReadonly()).Target;
    }
"""


class Departures(unittest.TestCase):
    def test_read_serialized_values_and_source_hour_switch(self):
        record, hours = settings(TYPES, FIELDS)
        self.assertEqual(hours, [11,16])
        self.assertEqual(chance(TYPES, "GetChance", record), [7.5,75])
        for args in (dict(Weight="1.5"), dict(Lo="-1"), dict(Day="nan"), dict(Peak="102")):
            with self.assertRaises(ValueError):
                chance(TYPES, "GetChance", settings(TYPES, dict(FIELDS,**args))[0])
        with self.assertRaises(ValueError):
            settings(TYPES.replace("h<16","h<=16"), FIELDS)

    def test_exit_matches_the_actual_field_and_not_a_similarly_named_one(self):
        text = """_stayMaxSeconds=Random.Range(t.Lo,t.Hi);
        public override async UniTask ReadyFinishState(CancellationToken token){
            await UniTask.WaitUntil(()=>Time.time-_startSeconds>data.Early,PlayerLoopTiming.Update,token);
        }"""
        values, _ = settings(TYPES, FIELDS)
        self.assertEqual(residence(text,values), dict(stay=[8,28],force=3))
        self.assertEqual(residence(text.replace("Early","Other"),values)["force"],9)
        with self.assertRaises(ValueError):
            residence(text,dict(values,Lo=45))

    def test_weighted_choices_follow_the_source_span_and_real_story_ids(self):
        series=[dict(key="Market",chapters=[3,1])]
        books=[dict(id="finish"),dict(id="else"),dict(id="begin")]
        data=dict(episodes=dict(series=series),chapters=books)
        fields, _ = settings(TYPES, FIELDS)
        def parse(source):
            return options(source, fields, data)
        self.assertEqual(parse(LOTTERY),[dict(category="Pie",weight=2),
                                         dict(category="Truffle",weight=9,requires="finish")])
        self.assertEqual(parse(LOTTERY.replace("{a,b}","{b,a}"))[0]["category"],"Truffle")
        for old,new in ((">=2",">=3"),(">=2",">2"),("MarketData","OtherData"),("{a,b}","{a,a}"),
                        ("?p.Premium:0","?p.Premium:1"),("s.AsReadonly","other.AsReadonly")):
            with self.subTest(value=new), self.assertRaises(ValueError):
                parse(LOTTERY.replace(old,new))

    def test_call_site_selects_the_episode_group(self):
        text = """void Setup(){p.Setup(1,2);} int TakeNextVoice(){int i=p.GetNext();p.UseNext();return i;}
                  ScenarioType GetScenarioType(){return ScenarioType.Other;}"""
        books = [dict(type="Other"),dict(type="Here",episode=1,rows=[dict(text="one")]),
                 dict(type="Here",episode=2,rows=[dict(text="two")])]
        self.assertEqual(voice_group(text,"Here",books), [2,3])
        with self.assertRaises(ValueError):
            voice_group(text.replace("p.UseNext","other.UseNext"),"Here",books)
        with self.assertRaises(ValueError):
            voice_group(text,"Here",books[:2])

    def test_scheduled_sources_are_covered_by_the_return_guard(self):
        script="""
        void PlayLeaveSeatKitchenSound(){
            if(_isTakeColdDrink){base.Owner.MotionSoundController.Ice();return;}
            switch((!IsTakeSnack())?Random.Range(0,2):3){
              case 0:base.Owner.MotionSoundController.A();break;
              case 1:base.Owner.MotionSoundController.B();break;
              default:base.Owner.MotionSoundController.Door();break;
            }
        }
        if(f.IsEndAnimation(clip)&&!base.Owner.MotionSoundController.Walk()){
          _soundPlayAtSeconds=Random.Range((Time.time-_startSeconds)*0.3f,_stayMaxSeconds*0.7f);
        }
        await UniTask.WaitUntil(()=>!base.Owner.MotionSoundController.Busy());
        """
        audio=dict(predicates=dict(Walk={},Busy=dict(sequences=["Door","Ice"],sounds=["a","b"])),
                   events=dict(A=dict(keys=["a"]),B=dict(keys=["b"])),sequences=dict(Door=[],Ice=[]))
        self.assertEqual(sounds(script,audio),dict(walk="Walk",kitchen="Busy",common=["A","B"],snack="Door",
                                                   cold="Ice",scale=[.3,.7]))
        for old,new in (("0.3f","2f"),("0,2","0,3"),("Walk()","Moved()"),("case 0:","case 1:")):
            with self.subTest(value=new),self.assertRaises(ValueError):
                sounds(script.replace(old,new),audio)
        audio["predicates"]["Busy"]["sounds"].pop()
        with self.assertRaises(ValueError):
            sounds(script,audio)
