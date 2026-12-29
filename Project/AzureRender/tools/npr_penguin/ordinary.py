"""Replay the ordinary-response rotation with the persistent neutral face and body layer."""
import argparse
import json
from pathlib import Path
import shutil
import sys


def run(player, tested_room, pipeline, output):
    sys.path[:0] = [str(pipeline),str(pipeline/"archive/npr_room"),str(pipeline/"tools"),str(pipeline/"tests/python")]
    from test_birthday_story_player import until
    from test_idle_face_player import OBSERVER, check_pose, payload
    from tools.npr_room.room_geometry import copy_room_asset
    from test_notes_player import playing
    from test_room_voice_player import opened_voice

    output.mkdir()
    resources = output/"runtime"
    resources.mkdir()
    profile = output/"profile"
    folder = output/"rotation"
    meta = json.loads((tested_room/"idle-face-receipt.json").read_bytes())
    voice = json.loads((tested_room/"voice-receipt.json").read_bytes())
    by_file = {Path(r["asset"]).name:r for r in voice["responses"]}
    assert len(by_file)==23
    project=output/"project"
    shutil.copytree(tested_room/"assets",project/"assets",copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
    shutil.copyfile(tested_room/"project.azureproject",project/"project.azureproject")
    script=project/"assets/pomodoro.lua"
    observer=OBSERVER.replace("local normalUpdate, stage, prior", "local neutralMask\nlocal normalUpdate, stage, prior")
    anchor='    if not audio or not actor then return end'
    observer=observer.replace(anchor,anchor+"""
    local preset=actor:get("azure.animator","expression")
    local mask=preset:match(',"morphs":(%[.*%])}')
    if not speaking and not neutralMask then neutralMask=mask end""")
    anchor='actor:get("azure.animator", "expression") == ""'
    assert observer.count(anchor)==1
    observer=observer.replace(anchor,"not speaking and neutralMask and mask==neutralMask and not preset:find('humanoidRotations',1,true)")
    with script.open("a",encoding="utf-8",newline="\n") as handle:
        handle.write(observer)
    groups = []
    with playing(player,project/"project.azureproject",resources,profile,folder) as (click,_,_,_):
        for index in range(24):
            click("room-voice-talk")
            until(lambda:len(opened_voice(folder))==index+1,12,"Missing normal response")
            filename = opened_voice(folder)[-1]
            if index==23:
                assert filename != opened_voice(folder)[-2]
                break
            row = by_file[filename]
            asset = "assets:/"+row["asset"]
            def matches(slot):
                record = payload(profile,slot)
                return record and record[1]==asset
            until(lambda:matches("face-observe-2"),15,"Missing native mouth samples")
            samples = [payload(profile,"face-observe-"+str(i)) for i in (1,2)]
            assert all(s[1]==asset for s in samples)
            delta = check_pose(samples,row["faceMotion"],meta["program"],meta["targets"])
            until(lambda:matches("face-released"),15,"Expected the neutral expression after speech")
            groups.append(dict(asset=asset,face=row["faceMotion"],mouthChange=delta))
    assert len({r["asset"] for r in groups})==23
    (output/"summary.json").write_text(json.dumps(dict(groups=groups,cleanExits=1,repeatAvoided=True),indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("player","tested-room","pipeline","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    run(**{k:v.resolve() for k,v in vars(parser.parse_args()).items()})
