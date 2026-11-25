"""Replay the thirteenth-chapter gate, six cicada lines, one-time award and saved ambience."""
import argparse
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.npr_room.room_geometry import copy_room_asset
from reference_inventory import digest
from test_ambient_room_player import opened_ambient
from test_birthday_story_player import until
from test_idle_face_player import payload
from test_notes_player import playing
from test_room_voice_player import opened_voice
from test_unlock_room_player import save


def select_sound(click):
    click("ambient-toggle")
    for page in range(6):
        try:
            click("ambient-select-15")
            return
        except AssertionError as error:
            detail, = error.args
            if not isinstance(detail,dict) or detail.get("message") not in (
                    "Game UI target has no pointer interaction","Game UI target is outside the viewport"):
                raise
            if page == 5:
                raise
            click("ambient-page-next")


def verify(player,resources,room,output):
    output.mkdir()
    receipt=json.loads((room/"cicada-story-receipt.json").read_bytes())
    target,profile=output/"room",output/"profile"
    assets=target/"assets"
    shutil.copytree(room/"assets",assets,copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
    project=target/"project.azureproject"
    shutil.copyfile(room/project.name,project)
    script=assets/"pomodoro.lua"
    text=script.read_text(encoding="utf-8")
    anchor="function() return translate(opening_tags) end, setHeroineState)"
    assert text.count(anchor)==1
    script.write_text(text.replace(anchor,anchor[:-1]+", function(n) return n and 1 or .07 end)"),encoding="utf-8",newline="\n")
    expected=[Path(row["asset"]).name for row in receipt["clips"]]
    assert all(digest(assets/r["asset"])==r["sha256"] for r in receipt["clips"])
    group,award=receipt["group"],receipt["award"]
    baseline=[1,["tutorial_01",*[f"main_{i:02}" for i in range(1,13)],"smalltalk_01","smalltalk_05"],[],[]]
    save(profile,project,"room-unlocks",baseline)
    locked=output/"locked"
    with playing(player,project,resources,profile,locked) as (click,_,_,_):
        select_sound(click)
        click("ambient-mute")
        assert receipt["ambientUuid"] not in opened_ambient(locked) and payload(profile,"ambient") is None
        click("ambient-toggle")
        click("room-voice-talk")
        until(lambda:opened_voice(locked),12,"Missing ordinary response before chapter 13")
        assert opened_voice(locked)[0] not in expected
    baseline[1].append("main_13")
    save(profile,project,"room-unlocks",baseline)
    first=output/"interrupted"
    with playing(player,project,resources,profile,first) as (click,_,_,_):
        click("room-voice-talk")
        until(lambda:opened_voice(first),12,"Cicada talk did not start")
        assert opened_voice(first)==expected[:1]
    assert payload(profile,"room-unlocks")==baseline
    full=output/"complete"
    conn={}
    def ready(_,call):
        conn["call"]=call
    sequence=[]
    def completed():
        state=json.loads(conn["call"]("query",name="game.state"))
        actors=[a for a in state["animations"] if a["node"].startswith("heroine-")]
        assert len(actors)==7 and len({(a["clip"],a["time"]) for a in actors})==1
        if not sequence or sequence[-1]!=actors[0]["clip"]:
            sequence.append(actors[0]["clip"])
        return group in payload(profile,"room-unlocks")[1]
    with playing(player,project,resources,profile,full,on_ready=ready) as (click,_,_,shot):
        click("room-voice-talk")
        shot("cicada.png")
        until(completed,150,"Cicada talk did not complete")
        assert opened_voice(full)==expected
        select_sound(click)
        click("ambient-mute")
        until(lambda:receipt["ambientUuid"] in opened_ambient(full),10,"Missing unlocked cicada sound")
    assert payload(profile,"room-unlocks")==[1,[*baseline[1],group],[],[]]
    awards=payload(profile,"room-achievements")
    assert awards and awards[1].count(award) == 1
    final=output/"reopened"
    with playing(player,project,resources,profile,final) as (click,_,_,_):
        until(lambda:receipt["ambientUuid"] in opened_ambient(final),10,"Missing restored ambience")
        click("room-voice-talk")
        until(lambda:opened_voice(final),12,"Previously seen talk did not start")
        assert opened_voice(final)==expected[:1]
    assert payload(profile,"room-achievements")==awards
    graph=json.loads((assets/"heroine/humanoid-motion.json").read_bytes())
    body={s["name"]:s["clip"] for s in graph["states"]}
    required=[body["story-"+name] for name in ("Base001","Motion3_Start_PressHands","Base001_Motion12_Start_Nod")]
    assert set(required)<=set(sequence),(sequence,required)
    report=dict(group=group,rows=receipt["rows"],audioSHA256=[r["sha256"] for r in receipt["clips"]],
                sourceInventorySHA256=receipt["storySHA256"],playerSHA256=digest(player),award=award,
                observedAnimationClips=sequence,synchronizedParts=7,seenReopened=True,processes=4,
                firstFrameSHA256=digest(full/"cicada.png"),originalAmbient=receipt["ambientUuid"],
                fixtureControllerSHA256=digest(script),controllerSHA256=digest(room/"assets/pomodoro.lua"))
    (output/"verification.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("player","resources","room","output"):
        parser.add_argument("--"+name,type=Path,required=True)
    verify(**vars(parser.parse_args()))
