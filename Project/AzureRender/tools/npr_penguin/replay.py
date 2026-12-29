"""Exercise the layered fifth conversation on the real character through the room's talk button."""
import argparse
import gzip
import json
from pathlib import Path
import shutil
import sys
import time


def load(path):
    return json.loads(path.read_bytes())


def run(room, pipeline, player, output, width=1280, height=720):
    sys.path[:0] = [str(pipeline),str(pipeline/"archive/npr_room"),str(pipeline/"tools"),str(pipeline/"tests/python")]
    from tools.npr_room.room_geometry import copy_room_asset
    from test_notes_player import playing
    from test_unlock_room_player import save
    from test_room_voice_player import opened_voice
    from test_smalltalk_player import payload
    output.mkdir()
    project_root = output/"room"
    shutil.copytree(room,project_root,copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
    project = project_root/"project.azureproject"
    script = project_root/"assets/pomodoro.lua"
    original = script.read_text(encoding="utf-8")
    def once(old,new):
        nonlocal original
        if original.count(old)!=1:
            raise ValueError(f"Expected one replay target: {old}")
        original=original.replace(old,new)
    # The choice draw is the same deterministic input as the existing chapter-ten room replay.
    anchor="function() return translate(opening_tags) end, setHeroineState, chapterPerformance)"
    once(anchor,anchor[:-1]+", function(n) return n or .04 end)")
    trace=Path(__file__).with_name("trace.lua").read_text(encoding="utf-8")
    once("function new_spoken_chapter_performance(",trace+"\nfunction new_spoken_chapter_performance(")
    once("    local advance = face.update", "    local traceSpeaking, traceEntered = false, false\n    local advance = face.update")
    once("local look = assert(settings.look[tostring(row.row)])","traceRow = row.row\n            local look = assert(settings.look[tostring(row.row)])")
    once("            face:voice(speaking)","            traceSpeaking = speaking\n            face:voice(speaking)")
    once("        advance(self, dt)","""        advance(self, dt)
        if not traceEntered then
            host:write_save("penguin-enter", {host:find("heroine-face"):get("azure.animator","expression"),
                host:find("heroine-body"):get("azure.animator","expression")})
            traceEntered = true
        end
        recordPerformance(host,playing and traceSpeaking,playing,dt,settings.tracks.keys,clock)
        if not playing and not face:isActive() then traceRow = 0 end""")
    script.write_text(original,encoding="utf-8",newline="\n")
    baseline=[1,["tutorial_01",*[f"main_{i:02}" for i in range(1,11)],"smalltalk_01"],[],[]]
    profile=output/"profile"
    save(profile,project,"room-unlocks",baseline)
    resources=output/"runtime"
    resources.mkdir()
    frames=output/"frames"
    frames.mkdir()
    folder=output/"complete"
    channel={}
    samples=[]
    capture_states=[]
    def ready(_,call):
        channel["call"]=call
    opts=["--width",str(width),"--height",str(height),"--capture-dir",str(frames),"--capture-fps","30","--capture-frames","2400"]
    with playing(player,project,resources,profile,folder,on_ready=ready,player_args=opts) as (click,_,_,shot):
        click("room-voice-talk",wait=10)
        deadline=time.monotonic()+240
        while time.monotonic()<deadline:
            state=json.loads(channel["call"]("query",name="game.state"))
            assert not state["scriptErrors"] and not state["presentationErrors"],state["scriptErrors"]
            actors=[x for x in state["animations"] if x["node"].startswith("heroine-")]
            assert len(actors)==7
            samples.append(actors)
            capture_states.append({"gameFrame":state["frame"],"clip":actors[0]["clip"],"time":actors[0]["time"],
                                   "blend":actors[0]["blend"],"previousClip":actors[0]["previousClip"]})
            if "smalltalk_05" in payload(profile,"room-unlocks")[1]:
                channel["call"]("wait-frames",frames=45)
                break
            time.sleep(.12)
        else:raise TimeoutError("The chapter did not finish")
    expected=[Path(m["asset"]).name for m in load(room/"smalltalk-penguin-receipt.json")["clips"]]
    assert opened_voice(folder)==expected
    seq=[]
    for actors in samples:
        assert len({(a["clip"],a["time"]) for a in actors})==1
        if not seq or seq[-1]!=actors[0]["clip"]:seq.append(actors[0]["clip"])
    assert seq==[0,37,38,39,0],seq
    rows=[]
    directory,=profile.glob("project-*")
    for path in sorted(directory.glob("save-penguin-trace-*.json"),key=lambda p:int(p.stem.rsplit("-",1)[1])):
        rows.extend(load(path)["payload"])
    for name, data in (("expressions",rows),("body",samples),("capture-states",capture_states)):
        with gzip.open(output/(name+".json.gz"),"wt",encoding="utf-8") as stream:
            json.dump(data,stream,separators=(",",":"))
    assert [r[0] for r in rows]==list(range(len(rows))) and set(r[1] for r in rows)==set(range(1227,1234))
    assert not rows[-1][3] and rows[-1][4]==7 and not rows[-1][5]
    neutral = json.loads(payload(profile,"penguin-enter")[0])
    assert any(m["targetId"]=="blendShape1.Mouth_n" and abs(m["weight"]-.523)<1e-6 for m in neutral["morphs"])
    assert abs(rows[-1][12]-.325)<1e-6
    assert all(r[2] is False for r in rows if r[1]==1228)
    assert max(r[7] or 0 for r in rows if r[1]==1228)>.99
    assert max(r[8] or 0 for r in rows if r[1]==1231)>.99
    assert max(r[11] or 0 for r in rows if r[2])>.8
    assert any(r[5] for r in rows if r[1]==1229) and any(r[4]>=5 for r in rows if r[3])
    pictures=sorted(frames.glob("*.png"))
    assert len(pictures)>120 and all(p.stat().st_size>2000 for p in pictures)
    (output/"summary.json").write_text(json.dumps(dict(voices=expected,sequence=seq,
        scriptTicks=len(rows),nativeSamples=len(samples),captureFrames=len(pictures),captureFps=30,viewport=[width,height],
        sourceRows=sorted({r[1] for r in rows})),indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for key in ("room","pipeline","player","output"):
        p.add_argument("--"+key,type=Path,required=True)
    p.add_argument("--width",type=int,default=1280)
    p.add_argument("--height",type=int,default=720)
    args=vars(p.parse_args())
    run(**{k:v.resolve() if isinstance(v,Path) else v for k,v in args.items()})
