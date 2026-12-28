"""Validate per-source playback waits with unrelated names and timing constants."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_awaited_audio import sequences, refill


SOURCE = """
public void A(){ Run().Forget(); }
private async UniTaskVoid Run(){
    busy=true;
    try {
        PlayOne();
        await UniTask.WaitUntil(()=>!IsPlayingAmbientSe(AmbientSeType.Kick),PlayerLoopTiming.Update,this.GetCancellationTokenOnDestroy());
        await UniTask.Delay(TimeSpan.FromSeconds(0.125));
        PlayTwo();
        await UniTask.WaitUntil(()=>!IsPlayingAmbientSe(AmbientSeType.Bell),PlayerLoopTiming.Update,this.GetCancellationTokenOnDestroy());
    } finally { busy=false; }
}
public void B(){ Routine().Forget(); }
private async UniTaskVoid Routine(){
    second=true; CancellationToken token=this.GetCancellationTokenOnDestroy();
    try{
        await UniTask.Delay(TimeSpan.FromSeconds(1.25),ignoreTimeScale:false,PlayerLoopTiming.Update,token);
        await PlayAmbientSeAndWait(AmbientSeType.Hit,token);
    }finally{second=false;}
}
private async UniTask PlayAmbientSeAndWait(AmbientSeType x,CancellationToken token){
    PlayAmbientSe(x);await UniTask.Yield(token);
    await UniTask.WaitUntil(()=>!IsPlayingAmbientSe(x),PlayerLoopTiming.Update,token);
}
public bool Moving(){return IsPlayingAmbientSe(AmbientSeType.Kick);}
public bool Playing(){
    if(!busy&&!second&&!IsPlayingAmbientSe(AmbientSeType.Kick)){return IsPlayingAmbientSe(AmbientSeType.Hit);}
    return true;
}"""
RULES = dict(PlayOne=dict(keys=["Kick"]),PlayTwo=dict(keys=["Bell"]))
KEYS = {"Kick","Bell","Hit"}


class AwaitedAudioTests(unittest.TestCase):
    def test_order_wait_groups_and_source_delays(self):
        groups, queries = sequences(SOURCE, RULES, KEYS)
        self.assertEqual(groups, {"A":[dict(key="Kick",delay=0), dict(key="Bell",delay=.125)],
                                  "B":[dict(key="Hit",delay=1.25)]})
        self.assertEqual(queries, {"Moving":dict(sounds=["Kick"],sequences=[]),
                                   "Playing":dict(sounds=["Kick","Hit"],sequences=["A","B"])})

    def test_do_not_accept_a_mismatched_wait_or_a_different_async_path(self):
        for old,new in [("PlayOne();","PlayTwo();"),("busy=false","other=false"),("!busy","!unknown"),
                        ("0.125","-1"),("1.25","999"),("Hit,token","Wrong,token"),
                        ("PlayAmbientSe(x)","PlayAmbientSe(y)"),("1.25","Compute()"),
                        ("ignoreTimeScale:false","ignoreTimeScale:true"),("PlayOne();","Extra();PlayOne();"),
                        ("!IsPlayingAmbientSe(x)","IsPlayingAmbientSe(x)"),("Hit,token","Hit,other")]:
            with self.subTest(value=new),self.assertRaises(ValueError):
                sequences(SOURCE.replace(old,new),RULES,KEYS)

    def test_refill_uses_a_separate_cooldown(self):
        code = """
        private float _lastPourTimeSeconds;
        public bool IsNeedPourDrinks(){return IsEmpty();}
        public bool IsEmpty(){return _drinkRemainAmount<=0;}
        public bool CanPrepareColdDrinkLeave(){return GetOrDecideNextPourType()==NextPourType.Cold;}
        public bool IsNeedPourHotDrinks(){return GetOrDecideNextPourType()==NextPourType.Hot;}
        private NextPourType GetOrDecideNextPourType(){
          if(_nextPourType!=NextPourType.Undecided){return _nextPourType;}
          if(!IsNeedPourDrinks()||!HasIceMelted()||!HasMinPourIntervalElapsed()){return NextPourType.Undecided;}
          _nextPourType=((!LotteryIsColdDrinkPour())?NextPourType.Hot:NextPourType.Cold);return _nextPourType;}
        private bool HasMinPourIntervalElapsed(){
          if(_lastPourTimeSeconds<0f){return true;}return Time.time-_lastPourTimeSeconds>=72.5f;}
        public void PourColdDrinks(){_drinkRemainAmount=4;ApplyColdDrinkPouredState();_nextPourType=NextPourType.Undecided;}
        private void ApplyColdDrinkPouredState(){_lastPourTimeSeconds=Time.time;}
        private void ApplyHotDrinkPouredState(){_lastPourTimeSeconds=Time.time;}
        """
        self.assertEqual(refill(code,4),72.5)
        for old,new in [("72.5","0"),("=4","=3"),("<=0","<=2"),("!HasIceMelted()","HasIceMelted()"),
                        ("!LotteryIsColdDrinkPour","LotteryIsColdDrinkPour"),("=Time.time;","=0;")]:
            with self.subTest(value=new),self.assertRaises(ValueError):
                refill(code.replace(old,new),4)
