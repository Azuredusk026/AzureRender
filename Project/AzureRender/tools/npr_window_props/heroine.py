"""Sample the two original heroine action clips that dispatch the window and chair callbacks."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys


STATES=("Wild001_Motion8_OpenWindow","Wild001_Motion9_CloseWindow")


def load(path):
    return json.loads(path.read_bytes())


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source,"sha256").hexdigest()


def sample(source,pipeline,catalog,layout,unity,room,output):
    sys.path.insert(0,str(pipeline))
    from tools.npr_room.smalltalk_room import prepare_pose_batch
    graph_path=catalog/"source-lock/animation-graph.json"
    graph=load(graph_path)
    rig=catalog/"timer-motion-reference/timer-voice-rig.json"
    lock=load(room/"smalltalk-penguin-receipt.json")["sourcePose"]
    assert lock["rigSHA256"]==digest(rig) and lock["graphSHA256"]==digest(graph_path)
    assert graph["sourceSHA256"]==digest(source/graph["source"])
    clips=[]
    for state in STATES:
        native,=[state_data for state_data in graph["states"].values() if state_data["m_Name"]==state]
        path,=graph["externalAssets"][native["m_Motion"]["guid"]]
        assert native["m_Speed"]==1 and not native["m_SpeedParameterActive"]
        clips.append(path)
    output.mkdir()
    project=output/"Unity"
    assert prepare_pose_batch(source,clips,rig,layout,project,"window")==lock["avatarSHA256"]
    subprocess.run([unity,"-batchmode","-nographics","-quit","-projectPath",project,"-executeMethod",
                    "TimerHumanoidSampler.Run","-logFile",output/"unity.log"],
                   env=dict(os.environ,AZURE_NPR_MOTION_BATCH="window"),check=True,timeout=600)
    samples=project/"timer-voice-samples-window.json.gz"
    (output/"inputs.json").write_text(json.dumps(dict(rig=digest(rig),avatar=lock["avatarSHA256"],
        graph=digest(graph_path),clips=[dict(state=s,path=p,sha256=digest(source/p)) for s,p in zip(STATES,clips,strict=True)],
        samples=digest(samples)),indent=2)+"\n",encoding="utf8")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ("source","pipeline","catalog","layout","unity","room","output"):
        p.add_argument("--"+arg,type=Path,required=True)
    sample(**{k:v.resolve() for k,v in vars(p.parse_args()).items()})
