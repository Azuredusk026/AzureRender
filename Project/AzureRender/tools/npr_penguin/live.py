"""Measure the seven-line performance with the normal Player and audio clocks."""
import argparse
import json
from pathlib import Path
import sys
import time


def run(player, pipeline, tested_room, output):
    sys.path[:0]=[str(pipeline),str(pipeline/"archive/npr_room"),str(pipeline/"tools"),str(pipeline/"tests/python")]
    from test_notes_player import playing
    from test_unlock_room_player import save
    from test_idle_face_player import payload
    from test_room_voice_player import opened_voice
    output.mkdir()
    project=tested_room/"project.azureproject"
    resources=output/"runtime"
    resources.mkdir()
    profile=output/"profile"
    history=[1,["tutorial_01",*[f"main_{i:02}" for i in range(1,11)],"smalltalk_01"],[],[]]
    save(profile,project,"room-unlocks",history)
    folder=output/"room"
    with playing(player,project,resources,profile,folder) as (click,_,_,shot):
        click("room-voice-talk")
        deadline=time.monotonic()+180
        while "smalltalk_05" not in payload(profile,"room-unlocks")[1]:
            if time.monotonic()>deadline:
                raise TimeoutError("Expected smalltalk_05 to complete during normal playback")
            time.sleep(.1)
        shot("returned.png")
    source=json.loads((tested_room/"smalltalk-penguin-receipt.json").read_bytes())["clips"]
    assert opened_voice(folder)==[Path(record["asset"]).name for record in source]
    directory,=profile.glob("project-*")
    rows=[]
    for chunk in sorted(directory.glob("save-penguin-trace-*.json"),key=lambda p:int(p.stem.split("-")[-1])):
        rows.extend(json.loads(chunk.read_bytes())["payload"])
    assert [x[0] for x in rows]==list(range(len(rows))) and not rows[-1][3]
    lines=[]
    for record in source:
        audio=[x for x in rows if x[1]==record["row"] and x[2]]
        assert audio and any(x[11] and x[11]>.01 for x in audio)
        elapsed=sum(x[-1] for x in audio)
        assert abs(elapsed-record["seconds"]) < .05, (record["row"],elapsed,record["seconds"])
        lines.append(dict(row=record["row"],asset=record["asset"],sourceSeconds=record["seconds"],
                          speakingSteps=len(audio),simulatedSpeakingSeconds=elapsed))
    silent=[x for x in rows if x[1]==1228]
    assert all(not x[2] for x in silent) and abs(sum(x[-1] for x in silent)-3)<.02
    (output/"summary.json").write_text(json.dumps(dict(ticks=len(rows),silentSteps=len(silent),lines=lines),indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("player","pipeline","tested-room","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    run(**{k:v.resolve() for k,v in vars(parser.parse_args()).items()})
