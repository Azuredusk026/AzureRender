"""Sample the recovered sash and chair controllers at the original heroine event times."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()


def sample(source, unity, output):
    output.mkdir()
    project=output/"Unity"
    assets=source/"Assets"
    prepared=project/"Assets"
    (prepared/"Editor").mkdir(parents=True)
    (project/"Packages").mkdir()
    (project/"Packages/manifest.json").write_text('{"dependencies":{}}',encoding="utf-8")
    (project/"ProjectSettings").mkdir()
    shutil.copyfile(source/"ProjectSettings/ProjectVersion.txt",project/"ProjectSettings/ProjectVersion.txt")
    index={}
    for meta in (assets/"AnimationClip").glob("*.anim.meta"):
        guid=re.search(r"^guid: (\w+)",meta.read_text(encoding="utf-8-sig"),re.M)[1]
        index[guid]=meta.with_suffix("")
    wanted={assets/"AnimationClip"/(name+".anim") for name in ("anim_wild_window_0","anim_wild_window_close_0")}
    for name in ("WindowAnimationCtr","ChairAnimationCtr"):
        controller=assets/"AnimatorController"/(name+".controller")
        wanted.add(controller)
        refs=re.findall(r"m_Motion: \{fileID: 7400000, guid: ([a-f0-9]{32})",controller.read_text(encoding="utf-8-sig"))
        wanted.update(index[key] for key in refs)
    inputs={}
    for path in sorted(wanted):
        relative=path.relative_to(source)
        inputs[relative.as_posix()]=digest(path)
        target=project/relative
        target.parent.mkdir(parents=True,exist_ok=True)
        for ext in ("",".meta"):
            shutil.copyfile(str(path)+ext,str(target)+ext)
    shutil.copyfile(Path(__file__).with_name("WindowPropProbe.cs"),prepared/"Editor/WindowPropProbe.cs")
    subprocess.run([unity,"-batchmode","-nographics","-quit","-projectPath",project,"-executeMethod",
                    "WindowPropProbe.Run","-logFile",output/"unity.log"],timeout=600,check=True)
    result=project/"window-props.json"
    motion=json.loads(result.read_bytes())
    assert [m["name"] for m in motion["motions"]]==["OpenWindow","CloseWindow","OpenWindow"]
    assert all(len(m["samples"])==601 for m in motion["motions"])
    for name in ("WindowController","HeroineUseObjectController","NextActionSelector","HeroineStateWildOpenWindow","HeroineStateWildCloseWindow"):
        source_file=assets/"Scripts/Assembly-CSharp"/(name+".cs")
        inputs[source_file.relative_to(source).as_posix()]=digest(source_file)
    (output/"source.json").write_text(json.dumps(dict(files=inputs,samples=digest(result),editor=motion["editor"]),indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    for field in ("source","unity","output"):
        p.add_argument("--"+field,type=Path,required=True)
    sample(**{k:v.resolve() for k,v in vars(p.parse_args()).items()})
