"""Inspect live room transforms while playing the original open, close and tidy events."""
import argparse
import gzip
import json
from pathlib import Path
import shutil
import sys
import time


def run(player, pipeline, room, output, with_heroine=False):
    sys.path[:0]=[str(pipeline),str(pipeline/"archive/npr_room"),str(pipeline/"tools"),str(pipeline/"tests/python")]
    from tools.npr_room.room_geometry import copy_room_asset
    from tools.npr_room.story_chapters import lua_value
    from test_notes_player import playing
    from test_idle_face_player import payload

    output.mkdir()
    project=output/"project"
    shutil.copytree(room,project,copy_function=copy_room_asset,ignore=shutil.ignore_patterns(".azure"))
    assets=project/"assets"
    meta=json.loads((project/"window-props-receipt.json").read_bytes())
    level=json.loads((assets/"room.azurelevel").read_bytes())
    nodes={n["id"]:n for n in level["nodes"]}
    ids=[meta[k] for k in ("sash","chair","frame","glass")]
    for key in ids:
        parent=nodes[key].get("parentId")
        if parent and parent not in ids:
            ids.append(parent)
    actor=room/"window-heroine-receipt.json"
    bindings=json.loads(actor.read_bytes())["motions"] if with_heroine else {}
    dispatch="setHeroineState" if with_heroine else "function(state) windowProps:motion(state) end"
    with (assets/"pomodoro.lua").open("a",encoding="utf8",newline="\n") as file:
        file.write("\nlocal dispatchPropAction="+dispatch+"\nlocal propObserveIds="+lua_value(ids)+"\n"+
                   Path(__file__).with_name("observe.lua").read_text(encoding="utf8"))
    interface=assets/"timer.rml"
    ui=interface.read_text(encoding="utf8")
    assert ui.count("</body>")==1
    actions=("open","close","reopen","early","interrupt")
    descriptor=project/"project.azureproject"
    settings=json.loads(descriptor.read_bytes())
    for action in actions:
        settings["runtime"]["input"]["prop-test-"+action]=[]
    descriptor.write_text(json.dumps(settings,separators=(",",":"))+"\n",encoding="utf8")
    buttons="".join(f'<button id="prop-test-{v}" data-action="prop-test-{v}">{v}</button>' for v in actions)
    ui=ui.replace("</body>",'<div style="position: absolute; left: 15dp; top: 70dp;">'+buttons+'</div></body>')
    interface.write_text(ui,encoding="utf8",newline="\n")
    resources=output/"runtime"
    resources.mkdir()
    profile=output/"profile"
    archive=dict(ids=ids,parents=[nodes[k].get("parentId","") for k in ids],sessions=[])
    channel={}
    def ready(window,call):
        channel.update(window=window,call=call)
    def actor_sample():
        state=json.loads(channel["call"]("query",name="game.state"))
        assert not state["scriptErrors"] and not state["loadError"],state["scriptErrors"]
        parts=[v for v in state["animations"] if v["node"].startswith("heroine-")]
        assert len(parts)==7 and len({(v["clip"],v["time"]) for v in parts})==1
        return [parts[0]["clip"],parts[0]["time"]]
    for generation,actions in enumerate((("open","close","reopen"),("early","interrupt")),1):
        folder=output/f"play-{generation}"
        with playing(player,project/"project.azureproject",resources,profile,folder,on_ready=ready) as (click,_,_,shot):
            assert payload(profile,"prop-session")==[generation]
            initial=payload(profile,"prop-enter")
            if with_heroine:
                assert actor_sample()[0]==0
            shot("entry.png")
            native={}
            for action in actions:
                click("prop-test-"+action)
                deadline=time.monotonic()+48
                native[action]=[]
                captured=False
                while not payload(profile,"prop-done-"+action):
                    window=channel["window"]
                    if window.user.IsIconic(window.handle):
                        assert window.restore(),"The Player window could not resume"
                        print("Restored the minimized Player during",action,flush=True)
                    if time.monotonic()>deadline:
                        raise TimeoutError(f"Expected {action} to complete; last actor samples: {native[action][-4:]}")
                    if with_heroine:
                        sample=actor_sample()
                        native[action].append(sample)
                        if action in ("open","close","reopen") and not captured and 5.5<=sample[1]<7.5:
                            shot(action+"-moving.png")
                            captured=True
                    time.sleep(.12)
                if with_heroine and action in ("open","close","reopen"):
                    name="Wild001_Motion9_CloseWindow" if action=="close" else "Wild001_Motion8_OpenWindow"
                    index=bindings[name]["clipIndex"]
                    assert captured
                    assert all(clip==index for clip,_ in native[action]), (name,native[action][:5])
                    assert any(t>8 for _,t in native[action]), (name,native[action][-5:])
                elif with_heroine:
                    channel["call"]("wait-frames",frames=2)
                    native[action].append(actor_sample())
                    assert native[action][-1][0]==0
                shot(action+".png")
        directory,=profile.glob("project-*")
        files=sorted(directory.glob(f"save-prop-frames-{generation}-*.json"),key=lambda p:int(p.stem.split("-")[-1]))
        rows=[row for f in files for row in json.loads(f.read_bytes())["payload"]]
        assert {r[0] for r in rows}==set(actions)|{"end"}
        archive["sessions"].append(dict(enter=initial,actions=list(actions),rows=rows,native=native))
        pending=output/"observed.partial.gz"
        with gzip.open(pending,"wt",encoding="utf8") as file:
            json.dump(archive,file,separators=(",",":"))
        pending.replace(output/"observed.json.gz")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for name in ("player","pipeline","room","output"):
        p.add_argument("--"+name,type=Path,required=True)
    p.add_argument("--with-heroine",action="store_true")
    run(**{k:v.resolve() if isinstance(v,Path) else v for k,v in vars(p.parse_args()).items()})
