"""Author and publish a dialogue that waits for an object interaction."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import os
from pathlib import Path

from editor_test_host import EditorHost
from test_editor_reply_locales import click
from project_data import digest, read, save
from test_editor_story_timing import OPENING, SPOKEN, caption, fixture, publish, replay, shot, wait

ROWS = """local commands = {
    {command="Text", caption="Lift the pencil.", delay=0, hold=0.4},
    {command="ReadNextForScript"},
    {command="Text", caption="The ink is dry.", voice=true, pose="lift", delay=0, hold=2},
    {command="EndScenario"}
}
commands.signalAction = "stamp"
"""


def run(install, reader, root):
    root.mkdir(parents=True,exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project, script = fixture(root,reader,ROWS,[("stamp","Press the workshop stamp")])
    ref = "assets:/stamp-story.lua"
    file = project.parent/"assets/stamp-story.lua"
    file.write_text(script.replace('signalAction = "stamp"', 'signalAction = "unused"'),encoding="utf-8")
    editor = install/"bin/AzureRender.exe"
    with EditorHost(editor,project,root/"author") as host:
        host.edit("script.write",path=ref,value=script)
        host.edit("script.attach",node="observer",asset=ref)
        host.click("save")
        assert not host.workspace()["dirty"]
    with EditorHost(editor,project,root/"reopen") as host:
        assert not host.workspace()["dirty"]
        package = publish(host,install,root/"published")
    assert (package/"game/assets/stamp-story.lua").read_text(encoding="utf-8") == script
    query = dict(op="query",name="game.state")
    steps = [wait(5),click("enter"),wait(4),click("stamp"),wait(4),shot("opening"),
             wait(32),shot("gate"),click("next"),wait(90),query,shot("held")]
    records = {}
    profile = root/"profile"
    slot = profile/("project-"+read(project)["id"].encode().hex())/"save-print-read.json"
    for name,release in (("exit-at-gate",False),("interact",True)):
        folder = root/name
        actions = list(steps)
        if release:
            actions.extend([click("stamp"),wait(5),query,shot("response"),click("stamp"),wait(10),query])
        trace,decoded = replay(package,folder,profile,actions,300 if release else 160)
        caption(folder,"opening",OPENING)
        caption(folder,"gate","")
        caption(folder,"held","")
        samples = [json.loads(v["value"]) for req,v in zip(actions,read(folder/"validation.json")["steps"])
                   if req["op"] == "query"]
        assert samples[0]["audioStarts"] == 0 and samples[0]["animations"][0]["clip"] == 0
        voice = next((f for f,_,a in trace if a),None)
        if release:
            caption(folder,"response",SPOKEN)
            motion = next(f for f,clip,_ in trace if clip == 1)
            assert samples[0]["frame"] <= voice <= samples[1]["frame"] and abs(voice-motion) <= 1
            assert [s["audioStarts"] for s in samples] == [0,1,1]
            assert max(a for _,_,a in trace) == 1 and read(slot)["payload"] == [1,"print-workshop"]
        else:
            assert voice is None and all(clip == 0 for _,clip,_ in trace) and not slot.exists()
        assert decoded == [package/"game/assets/ready.wav"]
        records[name] = dict(samples=[dict(frame=s["frame"],audioStarts=s["audioStarts"]) for s in samples],
                             voiceFrame=voice,completed=slot.exists(),decoded=decoded[0].name)
    save(root/"summary.json", dict(source="tutorial_01_006",cases=records,scriptSha256=digest(file),
         readerSha256=digest(reader), manifestSha256=digest(package/"game_manifest.json"),fps=60,
         editorSha256=digest(editor),playerSha256=digest(package/"bin/AzurePlayer.exe")))


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("install","reader","output"):
        parser.add_argument("--"+key,type=Path,required=True)
    a=parser.parse_args()
    run(a.install.resolve(),a.reader.resolve(),a.output.resolve())
