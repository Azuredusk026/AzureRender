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


LIVE_EDITOR = EDITOR.parent.with_name("npr-study-live")/"AzureRender.exe"


def editor_plan(exe):
    # Keep the project hashes and the original experiment immutable.
    plan = read(FIXED/"plan.json")
    if exe != EDITOR:
        snapshot = exe.parent/"snapshot.json"
        files = read(snapshot)["files"]
        check(exe.name=="AzureRender.exe" and files[exe.name]==sha(exe), "Unverified editor")
        plan["identity"].update(editorSha256=files[exe.name],bundleSha256=sha(snapshot),files=len(files))
    return plan


def run(folder,mode,direct=None):
    exe = direct or (LIVE_EDITOR if LIVE_EDITOR.is_file() else EDITOR)
    plan = editor_plan(exe)
    check_inputs(plan,exe)
    folder.mkdir(parents=True,exist_ok=False)
    env = {k:v for k,v in os.environ.items() if not k.startswith(("VK_","AZURERENDER_"))}
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 0
    cycles = 1 if mode=="image" else 6
    save(folder/"widgets.json",buttons(cycles))
    env["AZURE_STUDY_BASELINE"] = "1"
    env["AZURERENDER_EDITOR_UI_ACTIONS"] = str(folder/"widgets.json")
    cmd = ["cmd.exe","/d","/c","OpenStudy.cmd","--smoke-frames",str(cycles*1200),
           "--runtime-report",str(folder/"runtime.json"),"--gpu-timing-output",str(folder/"timing.json")]
    if mode=="screen":
        cmd.append("--present-timing")
    image = exe.parent/"captures/editor_capture.png"
    if mode=="image":
        check(not image.exists(),"Leave existing capture intact")
        save(folder/"actions.json",[dict(frame=1080,command="edit",operation="viewport.capture",parameters={})])
        cmd.extend(["--editor-actions",str(folder/"actions.json")])
    receipt = dict(mode=mode,startedUtc=datetime.now(timezone.utc).isoformat(),
                   launcherSha256=sha(PROJECT/"OpenStudy.cmd"),displaySha256=sha(PROJECT/"study_window.py"),
                   identity=plan["identity"],cycles=cycles,frames=cycles*1200,
                   widgetSha256=sha(folder/"widgets.json"))
    if direct:
        # Compare two editor packages with fresh preferences at the same desktop size.
        env.update(AZURERENDER_RESOURCE_ROOT=str(exe.parent), VK_LOADER_LAYERS_DISABLE="~implicit~",
                   AZURERENDER_EDITOR_CONFIG=str(folder/"profile"))
        cmd = [str(exe),"--project",str(PROJECT/"project.azureproject"),"--width","1920","--height","1080",
               "--set","editor.scale=1.00","--gpu-timing",*cmd[4:]]
        receipt.update(entry="direct",window=[1920,1080],scale=1.0)
        del receipt["launcherSha256"],receipt["displaySha256"]
    else:
        receipt.update(entry="launcher")
    start = time.monotonic()
    subprocess.run(cmd,cwd=exe.parent if direct else PROJECT,env=env,startupinfo=None if direct else si,
                   timeout=2100 if direct else 45,check=True)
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
    check_inputs(plan,exe)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode",choices=["live","screen","image"],required=True)
    parser.add_argument("--output",type=Path,required=True)
    parser.add_argument("--exe",type=Path,help="Direct package comparison without CMD. Fixed 1920x1080.")
    args = parser.parse_args()
    run(args.output.resolve(),args.mode,args.exe.resolve(strict=True) if args.exe else None)
