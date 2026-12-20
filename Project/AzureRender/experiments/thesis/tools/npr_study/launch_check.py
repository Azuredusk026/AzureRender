"""Validate the normal CMD entry with real ImGui widget replay (Windows)."""
import argparse
from datetime import datetime, timezone
import os
from pathlib import Path
import subprocess
import time

from audit import check, read
from evidence import PROJECT, save, sha
from fixed_shot import EDITOR, check_inputs
from switch_trial import FIXED


def buttons(cycles):
    controls = [(40,"freeze"),(85,"reset"),(145,"scenes"),(152,"scene.1"),
                (196,"layer.1"),(232,"layer.2"),(268,"layer.3"),(304,"layer.4"),
                (340,"layer.5"),(376,"layer.0"),(412,"outline"),(448,"outline"),
                (480,"scenes"),(487,"scene.2"),(605,"path.1"),(670,"metrics"),
                (855,"path.2"),(1105,"metrics"),(1120,"path.0"),(1140,"scenes"),(1147,"scene.0")]
    return [dict(frame=i*1200+frame,action="click",target="npr."+target)
            for i in range(cycles) for frame,target in controls]


def run(folder,mode):
    plan = read(FIXED/"plan.json")
    check_inputs(plan,EDITOR)
    folder.mkdir(parents=True,exist_ok=False)
    env = {k:v for k,v in os.environ.items() if not k.startswith(("VK_","AZURERENDER_"))}
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 0
    cycles = 1 if mode=="image" else 6
    save(folder/"widgets.json",buttons(cycles))
    env["AZURERENDER_EDITOR_UI_ACTIONS"] = str(folder/"widgets.json")
    cmd = ["cmd.exe","/d","/c","OpenStudy.cmd","--smoke-frames",str(cycles*1200),
           "--runtime-report",str(folder/"runtime.json"),"--gpu-timing-output",str(folder/"timing.json")]
    if mode=="screen":
        cmd.append("--present-timing")
    image = EDITOR.parent/"captures/editor_capture.png"
    if mode=="image":
        check(not image.exists(),"Leave existing capture intact")
        save(folder/"actions.json",[dict(frame=1080,command="edit",operation="viewport.capture",parameters={})])
        cmd.extend(["--editor-actions",str(folder/"actions.json")])
    receipt = dict(mode=mode,startedUtc=datetime.now(timezone.utc).isoformat(),
                   launcherSha256=sha(PROJECT/"OpenStudy.cmd"),displaySha256=sha(PROJECT/"study_window.py"),
                   identity=plan["identity"],cycles=cycles,frames=cycles*1200,
                   widgetSha256=sha(folder/"widgets.json"))
    start = time.monotonic()
    subprocess.run(cmd,cwd=PROJECT,env=env,startupinfo=si,timeout=45,check=True)
    # The CMD file starts a GUI process and returns. The two reports are written at shutdown.
    while time.monotonic()-start<480:
        if (folder/"runtime.json").exists() and (folder/"timing.json").exists():
            try:
                runtime = read(folder/"runtime.json")
                timing = read(folder/"timing.json")
                if "editorWorkspace" in runtime and "nprStudy" in runtime:
                    break
            except (ValueError,OSError):
                pass
        time.sleep(.5)
    else:
        raise TimeoutError("Editor did not produce its reports")
    time.sleep(1)
    receipt.update(seconds=time.monotonic()-start)
    ws = runtime["editorWorkspace"]
    live = runtime["nprStudy"]
    print("Window",timing["width"],timing["height"],"dpi",ws["dpi"],"clicks",len(buttons(cycles)))
    print("Study",live["lightingDraws"],live["scene"],"errors",str(ws["uiErrors"])[:200])
    if mode=="image":
        check(image.is_file(),"Missing live editor screenshot")
        receipt["imageSha256"] = sha(image)
    receipt.update(rawSha256={name:sha(folder/name) for name in
                   ("runtime.json","timing.json","timing.csv","widgets.json")})
    save(folder/"check.json",receipt)
    check(not ws["uiErrors"] and not ws["dirty"] and not any(x["dirty"] or x["playing"] for x in ws["history"]),
          "Editor state or interactions")
    check(live["recordedFrames"]==timing["samples"]==cycles*1200 and not live["frozen"] and
          live["scene"]=="assets:/01-portrait.azurelevel" and all(live["lightingDraws"]), "Final scene")
    check_inputs(plan,EDITOR)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode",choices=["live","screen","image"],required=True)
    parser.add_argument("--output",type=Path,required=True)
    args = parser.parse_args()
    run(args.output.resolve(),args.mode)
