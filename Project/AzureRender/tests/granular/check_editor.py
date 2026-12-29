"""使用原生编辑器验证沙丘参数修改、撤销、保存及工程迁移。"""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import shutil
import sys

from check_journey import require

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
from editor_test_host import EditorHost
from ocean_showcase import digest, reserve
from stream_capture import write

PROJECT = ENGINE / "projects/dune-sea"
COMPONENT = "azure.granular-surface"


def inputs(folder):
    return {p.name: digest(p) for p in [folder / "project.azureproject", *sorted((folder / "assets").glob("*"))]
            if p.is_file()}


def stage(source, copy):
    shutil.copytree(source / "assets", copy / "assets")
    shutil.copyfile(source / "project.azureproject", copy / "project.azureproject")
    require(inputs(copy) == inputs(source), "工程副本与原始输入不符")
    return copy / "project.azureproject"


def settings(folder):
    data = json.loads((folder / "assets/dunes.azurelevel").read_bytes())
    component, = [n["components"][COMPONENT] for n in data["nodes"] if n["id"] == "surface"]
    require(component["version"] == 1, "版本错误")
    values = component["data"]
    require(values["actor"] == "manny" and values["heightResource"] == "relief", "角色或地形引用丢失")
    return values


def same(folder, expected):
    actual = settings(folder)
    for name, value in expected.items():
        ok = math.dist(actual[name], value) < 1.e-5 if isinstance(value, list) else math.isclose(
            actual[name], value, abs_tol=1.e-5)
        require(ok, f"保存字段不符 {name}")


def verify(run, name, editor):
    reserve(run, 256)
    require(name and name not in (".", "..") and Path(name).name == name, "无效目录名")
    root = run / name
    root.mkdir()
    project, moved = root / "project", root / "迁移副本"
    binary = digest(editor)
    original = inputs(PROJECT)
    change = dict(depth=.055, recoverySeconds=8.75, smoothing=.009, rippleScale=1.15,
                  lightColor=[1.4, .4, .27], sparkle=.66, spray=.78, driftDensity=.46,
                  windSpeedMetersPerSecond=4.6, windDirectionDegrees=142.)
    invalid = dict(smoothing=.26, depth=-.01, heightResource="missing", actor="missing",
                   driftDensity=-.1, windSpeedMetersPerSecond=27., windDirectionDegrees=182.)
    prior = {k: settings(PROJECT)[k] for k in change}
    with EditorHost(editor, stage(PROJECT, project), root / "write") as host:
        host.edit("node.select", id="surface")
        host.edit("component.fields", type=COMPONENT, values=change)
        for field, value in invalid.items():
            host.edit("component.field", passed=False, type=COMPONENT, field=field, value=value)
        host.edit("history.undo")
        host.edit("document.save")
        same(project, prior)
        host.edit("history.redo")
        host.edit("document.save")
        same(project, change)
        require(not host.query("editor.dirty"), "保存后仍有未提交的修改")
    with EditorHost(editor, stage(project, moved), root / "reopen") as host:
        host.edit("node.select", id="surface")
        require(not host.query("editor.dirty"), "迁移副本有未保存的修改")
        host.edit("component.field", type=COMPONENT, field="depth", value=.062)
        host.edit("document.save")
        same(moved, dict(change, depth=.062))
    same(project, change)
    require(inputs(PROJECT) == original and digest(editor) == binary, "源工程或编辑器文件变化")
    write(root / "summary.json", dict(editor=binary, original=original, restored=prior, saved=change,
                                      moved=settings(moved), undo=True, redo=True, invalidWritesRejected=len(invalid),
                                      physicalInput=False))
    print("Dune authoring passed", binary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--name", default="dune-editor")
    args = parser.parse_args()
    verify(args.run.resolve(), args.name, args.editor.resolve(strict=True))
