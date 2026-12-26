"""用编辑器生产命令修改水体，核对撤销、重做、保存及搬移重开。"""
import argparse
import math
from pathlib import Path
import shutil

from capture_variants import SOURCE, digest, ensure, project_inputs, read, reserve, stage, write
from editor_test_host import EditorHost

TYPE = "azure.water-medium"


def settings(project):
    level = read(project / "assets/underwater.azurelevel")
    data = next(n for n in level["nodes"] if n["id"]=="ocean")["components"][TYPE]
    ensure(data["version"] == 1, "组件版本变化")
    return data["data"]


def same(data, values):
    for name, target in values.items():
        if isinstance(target, list):
            ensure(len(data[name]) == len(target) and math.dist(data[name],target)<1.e-5, name)
        else:
            ensure(math.isclose(data[name],target,abs_tol=1.e-5), name)


def run(root, folder, executable):
    project, source = stage(root, folder, [1])
    original = settings(project)
    sample = dict(causticStrength=.75, causticDepthMeters=6.5, snowDensity=3., snowBrightness=2.,
                  driftMetersPerSecond=[.04,-.03,.08], wideGlow=.25, vignette=.15,
                  focusDistanceMeters=3., defocusPixels=2., windowSlopeScale=.48, diagnostic=7)
    defaults = dict(diagnostic=0, windowSlopeScale=1.)
    original = {**defaults, **original}
    old = {key:original[key] for key in sample}
    binary = digest(executable)
    with EditorHost(executable, project / "project.azureproject", folder / "author") as host:
        host.edit("node.select", id="ocean")
        host.edit("component.fields", type=TYPE, values=sample)
        host.edit("component.field", passed=False, type=TYPE, field="snowDensity", value=9.)
        host.edit("component.field", passed=False, type=TYPE, field="windowSlopeScale", value=1.5)
        host.edit("history.undo")
        host.edit("document.save")
        restored = settings(project)
        same({**defaults, **restored}, old)
        host.edit("history.redo")
        host.edit("document.save")
        same(settings(project),sample)
        ensure(not host.query("editor.dirty"), "保存后仍有未保存操作")
    reserve(root,110)
    moved = folder / "迁移副本"
    shutil.copytree(project / "assets", moved / "assets")
    shutil.copyfile(project / "project.azureproject", moved / "project.azureproject")
    ensure(project_inputs(project)==project_inputs(moved), "搬移丢失工程文件")
    with EditorHost(executable, moved / "project.azureproject", folder / "reopen") as host:
        host.edit("node.select", id="ocean")
        ensure(not host.query("editor.dirty"), "重开时关卡有未保存操作")
        host.edit("component.field", type=TYPE, field="diagnostic", value=6)
        host.edit("document.save")
        same(settings(moved),dict(sample,diagnostic=6))
    same(settings(project),sample)
    ensure(project_inputs(SOURCE)==source and digest(executable)==binary, "编辑期间源工程或程序变化")
    result = dict(editor=binary, restored=old, saved=sample, moved=settings(moved),
                  undo=True, redo=True, invalidWriteRejected=True, physicalInput=False)
    write(folder / "summary.json",result)
    print("Water authoring passed", binary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--name", default="water-editor")
    options = parser.parse_args()
    ensure(options.name not in ("",".","..") and Path(options.name).name == options.name, "任务目录名无效")
    root = options.run.resolve()
    run(root,root / options.name,options.editor.resolve())
