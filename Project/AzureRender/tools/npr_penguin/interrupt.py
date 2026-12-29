"""Close and reopen the real room during the penguin loop and verify that episode progress and face reset."""
import argparse
import json
from pathlib import Path
import sys
import time


def run(output, tested_room, pipeline, player):
    sys.path[:0] = [str(pipeline),str(pipeline/"archive/npr_room"),str(pipeline/"tools"),str(pipeline/"tests/python")]
    from test_notes_player import playing
    from test_unlock_room_player import save
    from test_smalltalk_player import payload
    from test_room_voice_player import opened_voice
    output.mkdir()
    project=tested_room/"project.azureproject"
    profile=output/"profile"
    baseline=[1,["tutorial_01",*[f"main_{i:02}" for i in range(1,11)],"smalltalk_01"],[],[]]
    save(profile,project,"room-unlocks",baseline)
    resources=output/"runtime"
    resources.mkdir()
    marks={}
    def ready(_,call):
        marks["call"]=call
    with playing(player,project,resources,profile,output/"interrupted",on_ready=ready) as (click,_,_,screenshot):
        click("room-voice-talk", wait=10)
        deadline=time.monotonic()+90
        while time.monotonic()<deadline:
            state=json.loads(marks["call"]("query",name="game.state"))
            assert not state["scriptErrors"] and not state["presentationErrors"]
            parts=[a for a in state["animations"] if a["node"].startswith("heroine-")]
            if len(parts)==7 and all(a["clip"]==38 for a in parts):
                screenshot("loop.png")
                break
            time.sleep(.12)
        else:raise TimeoutError("Expected the seven original parts to enter the loop")
    assert payload(profile,"room-unlocks")==baseline
    initial=payload(profile,"penguin-enter")
    directory,=profile.glob("project-*")
    first=directory/"save-penguin-enter.json"
    stamp=first.stat().st_mtime_ns
    with playing(player,project,resources,profile,output/"reopened",on_ready=ready) as (click,_,_,screenshot):
        assert first.stat().st_mtime_ns > stamp
        reopened=payload(profile,"penguin-enter")
        old_face,old_body=map(json.loads,initial)
        face,body=map(json.loads,reopened)
        assert face["morphs"] == old_face["morphs"] and not face.get("humanoidRotations")
        assert any(m["targetId"]=="blendShape1.Mouth_n" and abs(m["weight"]-.523)<1e-6 for m in face["morphs"])
        assert len(body["bones"])==7 and [b["path"] for b in body["bones"]]==[b["path"] for b in old_body["bones"]]

        state=json.loads(marks["call"]("query",name="game.state"))
        parts=[a for a in state["animations"] if a["node"].startswith("heroine-")]
        assert len(parts)==7 and all(a["clip"]==0 for a in parts)
        click("room-voice-talk",wait=10)
        deadline=time.monotonic()+15
        while not opened_voice(output/"reopened") and time.monotonic()<deadline:
            time.sleep(.1)
        voices=opened_voice(output/"reopened")
        expected=json.loads((tested_room/"smalltalk-penguin-receipt.json").read_bytes())["clips"]
        assert voices[0]==Path(expected[0]["asset"]).name
        screenshot("first.png")
    assert payload(profile,"room-unlocks")==baseline
    result=dict(interruptedClip=38,parts=7,reopenedClip=0,resetMorphs=face["morphs"],idleBoneCount=len(body["bones"]),firstVoice=voices[0])
    (output/"summary.json").write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ("output","tested-room","pipeline","player"):
        p.add_argument("--"+arg, type=Path,required=True)
    run(**{k:v.resolve() for k,v in vars(p.parse_args()).items()})
