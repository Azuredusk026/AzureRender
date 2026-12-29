"""Add a neutral reply to an authored pool and verify two complete published rotations."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path

from editor_test_host import EditorHost
from test_editor_reply_face import CATALOG, REV, prepare_project, verify
from project_data import digest, read, save
from test_editor_story_timing import publish


def run(install, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    neutral = dict(id="neutral", group="clickheroine_normal_002", expression=-1, label="Fresh sheet", recording="retake")
    rows = [*CATALOG, neutral]
    project, expanded = prepare_project(root, rows)
    editor = install/"bin/AzureRender.exe"
    script = project.parent/"assets/faces.lua"
    marker = ',\n{id="neutral",label="Fresh sheet",expression=-1,delay=0,hold=1,mouth=true}'
    assert expanded.count(marker) == 1
    script.write_text(expanded.replace(marker,""),encoding="utf-8")
    with EditorHost(editor, project, root/"author") as host:
        host.edit("script.attach",node="observer",asset="assets:/faces.lua")
        host.click("save")
        host.edit("script.write",path="assets:/faces.lua",value=expanded)
        host.edit("script.reload",backend="lua")
        host.click("save")
        assert not host.workspace()["dirty"]
    with EditorHost(editor, project, root/"reopen") as host:
        package = publish(host, install, root/"published")
    assert (package/"game/assets/faces.lua").read_text(encoding="utf-8")==expanded
    expected={"paper":("paper.wav",.24,.80),"ink":("ink.wav",.72,.44),"neutral":("retake.wav",0,.60)}
    observations=verify(package,root/"rotation",expected,[True]*6)
    sequence=[r["row"] for r in observations]
    assert set(sequence[:3])==set(sequence[3:])==set(expected) and sequence[2]!=sequence[3]
    report=read(root/"rotation/runtime.json")
    for row in observations:
        if row["row"]=="neutral":
            interval=[f for f in report["routeFrames"] if row["audioFrame"]<=f["frame"]<=row["neutralBy"]]
            assert interval and all(f["animations"][0]["morph"][0]==0 for f in interval)
    save(root/"summary.json",dict(revision=REV,rows=rows,cases=observations,sequence=sequence,activeClicks=6,
         starts=report["audioStarts"],fps=60,manifestSha256=digest(package/"game_manifest.json"),
         editorSha256=digest(editor),playerSha256=digest(package/"bin/AzurePlayer.exe")))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("install","output"):
        parser.add_argument("--"+name,type=Path,required=True)
    a=parser.parse_args()
    run(a.install.resolve(),a.output.resolve())
