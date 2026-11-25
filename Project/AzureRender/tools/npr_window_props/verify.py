"""Compare native room parent/child transforms with source Animator poses."""
import argparse
import gzip
import json
import math
from pathlib import Path

import numpy as np


def load(path):
    return json.loads(path.read_bytes())


def matrix(position, rotation, scale=(1,1,1)):
    x,y,z=map(math.radians,rotation)
    cx,cy,cz=map(math.cos,(x,y,z))
    sx,sy,sz=map(math.sin,(x,y,z))
    rx=np.array([[1,0,0],[0,cx,-sx],[0,sx,cx]])
    ry=np.array([[cy,0,sy],[0,1,0],[-sy,0,cy]])
    rz=np.array([[cz,-sz,0],[sz,cz,0],[0,0,1]])
    result=np.eye(4)
    result[:3,:3]=rz@ry@rx@np.diag(scale)
    result[:3,3]=position
    return result


def source_matrices(pose):
    q=pose["chairRotation"]
    s=pose["sash"]
    c=pose["chair"]
    yaw=math.degrees(2*math.atan2(-q["y"],q["w"]))
    return matrix([s["x"],s["y"],-s["z"]],(0,0,0)),matrix([c["x"],c["y"],-c["z"]],(0,yaw,0))


def verify(source, room, play, output):
    report=load(source/"Unity/window-props.json")
    level=load(room/"assets/room.azurelevel")
    exchange=load(room/"assets/RoomScene-WithCamera.azuresceneexchange")
    meta=load(room/"window-props-receipt.json")
    mapped=level["sceneImports"]["RoomScene"]["nodeMap"]
    by_id={n["id"]:n for n in exchange["nodes"]}
    with gzip.open(play/"observed.json.gz","rt",encoding="utf8") as inp:
        data=json.load(inp)
    ids=data["ids"]
    members={mapped[k]:v for k,v in by_id.items() if k in mapped and mapped[k] in ids}
    assert set(members)==set(ids)
    base={k:np.array(n["localTransform"]["matrix"]).reshape(4,4).T for k,n in members.items()}
    parents=dict(zip(ids,data["parents"],strict=True))
    def world(k,local):
        return world(parents[k],local)@local[k] if parents[k] else local[k]
    worst=0.
    samples=0
    observed={}
    def compare(values,reference):
        nonlocal worst,samples
        actual={}
        for k,(position,rotation,scale) in zip(ids,values,strict=True):
            actual[k]=matrix(position,rotation,scale)
        expected=dict(base)
        expected[meta["sash"]],expected[meta["chair"]]=source_matrices(reference)
        error=max(float(np.max(np.abs(world(k,actual)-world(k,expected)))) for k in ids[:4])
        assert error < 5e-5,(samples,error,values[:2],reference)
        worst=max(worst,error)
        samples+=1
        return actual
    assert len(data["sessions"])==2
    for iteration,session in enumerate(data["sessions"]):
        compare(session["enter"],report["idle"])
        expected_actions=(["open","close","reopen"],["early","interrupt"])[iteration]
        assert session["actions"]==expected_actions
        finished=[]
        previous=None
        next_frame=0
        for action,time,values in session["rows"]:
            if action=="end":
                assert previous==expected_actions[len(finished)]
                limit={"early":.1,"interrupt":5}.get(previous,10)
                assert limit<=time<=limit+1/report["fps"]+1e-6
                if previous in ("early","interrupt"):
                    compare(values,report["motions"][1 if previous=="early" else 0]["tidy"])
                else:
                    compare(values,motion["samples"][-1])
                finished.append(previous)
                next_frame=0
                continue
            previous=action
            index={"open":0,"close":1,"reopen":2,"early":0,"interrupt":0}[action]
            motion=report["motions"][index]
            sample=time*report["fps"]
            assert abs(sample-next_frame)<1e-4,(action,sample,next_frame)
            next_frame+=1
            key=min(round(sample),len(motion["samples"])-1)
            actual=compare(values,motion["samples"][key])
            sash=actual[meta["sash"]][2,3]
            chair=actual[meta["chair"]]
            stats=observed.setdefault(action,dict(frames=0,minSash=sash,maxSash=sash,maxChairYaw=0.))
            stats["frames"]+=1
            stats["minSash"]=min(stats["minSash"],sash)
            stats["maxSash"]=max(stats["maxSash"],sash)
            stats["maxChairYaw"]=max(stats["maxChairYaw"],abs(math.degrees(math.atan2(chair[0,2],chair[0,0]))))
        assert finished==expected_actions
    for action in ("open","close","reopen"):
        assert observed[action]["maxSash"]-observed[action]["minSash"]>.3
        assert observed[action]["maxChairYaw"]>1 and observed[action]["frames"]>=600
    result=dict(samples=samples,observed=observed,maxWorldMatrixElementError=worst,nodesCompared=ids[:4],
                sourceTriggers=[dict(action=m["name"],chairSeconds=m["chairEvent"],sashSeconds=m["sashEvent"]) for m in report["motions"][:2]],
                reopenedClosed=True,earlyAndMidActionTidied=True)
    actor=room/"window-heroine-receipt.json"
    if actor.exists():
        motions=load(actor)["motions"]
        polls={}
        for session in data["sessions"]:
            for action,records in session["native"].items():
                assert records,action
                if action in ("early","interrupt"):
                    assert records[-1][0]==0,action
                    if action=="interrupt":
                        index=motions["Wild001_Motion8_OpenWindow"]["clipIndex"]
                        assert any(clip==index and t>4 for clip,t in records)
                else:
                    name="Wild001_Motion9_CloseWindow" if action=="close" else "Wild001_Motion8_OpenWindow"
                    index=motions[name]["clipIndex"]
                    assert all(clip==index for clip,_ in records)
                    assert max(t for _,t in records)>8
                polls[action]=dict(count=len(records),first=records[0],last=records[-1])
        result["synchronizedActorPolls"]=polls
    output.write_text(json.dumps(result,indent=2)+"\n",encoding="utf8")
    print(json.dumps(result))


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for f in ("source","room","play","output"):
        p.add_argument("--"+f,type=Path,required=True)
    verify(**{k:v.resolve() for k,v in vars(p.parse_args()).items()})
