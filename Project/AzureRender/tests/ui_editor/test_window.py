"""Driven through production editor commands and replayed window input."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import uuid

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "python"))
import engine_paths
from editor_test_host import EditorHost
from test_editor_publish_receipt import screenshot


def fixture(output, name="hud", *, enabled=True):
    root = output / (name if enabled else "off")
    shutil.copytree(HERE / "fixtures" / name, root, ignore=shutil.ignore_patterns(".azure"))
    file = root / "project.azureproject"
    if not enabled:
        config = json.loads(file.read_bytes())
        config["plugins"] = [dict(id="ui-editor", enabled=False)]
        file.write_text(json.dumps(config), encoding="utf-8")
    return file


def widgets(host):
    state = host.workspace()
    assert not state["uiErrors"], state["uiErrors"]
    return state["widgets"]


def click(host, target):
    controls = widgets(host)
    assert target in controls, (target, sorted(k for k in controls if "ui." in k or k.startswith("tab.")))
    host.click(target)


def capture(host, label):
    shot = screenshot(host, "ui-" + label + "-" + uuid.uuid4().hex[:8])
    return dict(image=shot.name, sha256=hashlib.sha256(shot.read_bytes()).hexdigest())


def hierarchy(host, project):
    path = project.parent / "assets/hud.rml"
    before = path.read_bytes()
    assert "ui-editor" in host.workspace()["plugins"]
    click(host, "tab.ui-hierarchy")
    state = host.edit("ui.describe")
    assert state["loaded"] and not state["dirty"], state
    group = next(n for n in state["nodes"] if n["attributes"].get("id") == "popup")
    click(host, "ui.node." + str(group["key"]))
    click(host, "tab.ui-palette")
    click(host, "ui.add.button")
    new = host.edit("ui.describe")
    assert new["dirty"] and new["id"] == "button-1" and path.read_bytes() == before, new
    child = next(n for n in new["nodes"] if n["key"] == new["key"])
    assert child["parent"] == group["key"]
    click(host, "tab.ui-hierarchy")
    click(host, "ui.up")
    click(host, "ui.unnest")
    moved = host.edit("ui.describe")
    assert moved["nodes"][0]["children"][-1] == moved["key"]
    click(host, "ui.delete")
    click(host, "ui.undo")
    assert host.edit("ui.describe")["nodes"] == moved["nodes"]
    click(host, "ui.redo")
    assert host.edit("ui.describe")["nodes"] == state["nodes"]
    for _ in range(4):
        host.edit("history.undo")
    assert not host.edit("ui.describe")["dirty"] and path.read_bytes() == before
    host.frames()
    return dict(capture=capture(host, "hierarchy"), originalNodes=len(state["nodes"]),
                inserted=child["attributes"]["id"], undoToClean=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--case", choices=["hierarchy"], default="hierarchy")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    project = fixture(output)
    with EditorHost(args.executable.resolve(), project, output, startup_timeout=80) as host:
        receipt = hierarchy(host, project)
        assert not host.workspace()["uiErrors"]
    (output / "result.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print(args.case, receipt)


if __name__ == "__main__":
    main()
