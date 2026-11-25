"""Exercise the wheel purchase and its visible rotating skin through the normal room menu."""
import argparse
import json
from pathlib import Path
import sys
import time

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from reference_inventory import digest
from test_notes_player import playing
from test_purchase_room_player import expect_hidden
from test_story_player import slot
from test_unlock_room_player import save


def verify(player,resources,room,output):
    output.mkdir()
    project=room/"project.azureproject"
    profile=output/"profile"
    frames, crops, times = {}, {}, []
    def capture(shot,name):
        path=shot(name+".png")
        frames[name]=digest(path)
        with Image.open(path) as im:
            crops[name]=np.asarray(im.convert("RGB"))[:105,650:850].copy()
    save(profile,project,"work-calendar",[2,[],[1,0,999],0])
    with playing(player,project,resources,profile,output/"insufficient") as (click,_,_,_):
        click("ambient-toggle")
        click("ferris-window")
        expect_hidden(click,"ferris-buy")
        assert slot(profile,"room-purchases") is None
    save(profile,project,"work-calendar",[2,[],[1,0,1000],0])
    wallet=[1,[["FerrisWheel",1000]]]
    endpoint={}
    def ready(_,call):
        endpoint["call"]=call
    def animation():
        state=json.loads(endpoint["call"]("query",name="game.state"))
        wheel,=[a for a in state["animations"] if a["node"]=="window-ferris-wheel"]
        assert wheel["clip"]==0
        times.append(wheel["time"])
    with playing(player,project,resources,profile,output/"purchase",on_ready=ready) as (click,_,_,shot):
        click("ambient-toggle")
        capture(shot,"locked")
        click("ferris-window")
        assert slot(profile,"room-purchases") is None
        click("ferris-buy")
        assert slot(profile,"room-purchases")==wallet
        capture(shot,"purchased")
        animation()
        time.sleep(2)
        capture(shot,"moving")
        animation()
        assert times[1]>times[0]
    with playing(player,project,resources,profile,output/"restored") as (click,_,_,shot):
        click("ambient-toggle")
        capture(shot,"restored")
        click("ferris-window")
        assert slot(profile,"room-windows")==[1,[["FerrisWheel",False]]]
        expect_hidden(click,"ferris-buy")
        capture(shot,"off")
    with playing(player,project,resources,profile,output/"restored-off") as (click,_,_,shot):
        click("ambient-toggle")
        capture(shot,"restored-off")
        click("ferris-window")
        assert slot(profile,"room-windows")==[1,[["FerrisWheel",True]]] and slot(profile,"room-purchases")==wallet
        capture(shot,"on-again")
    counts={k:int(np.any(v!=crops["locked"],axis=2).sum()) for k,v in crops.items()}
    movement=int(np.any(crops["purchased"]!=crops["moving"],axis=2).sum())
    assert max(counts["off"], counts["restored-off"]) < 20, counts
    assert min(counts[k] for k in ("purchased", "restored", "on-again")) > 4000, counts
    assert movement > 1000, movement
    result=dict(case=25,playerSHA256=digest(player),assemblySHA256=digest(room/"ferris-window-receipt.json"),
                frames=frames,windowRect=[650,0,850,105],windowChangedPixels=counts,movementPixels=movement,animatorSeconds=times,
                purchase=wallet[1],insufficient=999,coldReopens=2)
    (output/"verification.json").write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for field in ("player","resources","room","output"):
        parser.add_argument("--"+field,type=Path,required=True)
    verify(**vars(parser.parse_args()))
