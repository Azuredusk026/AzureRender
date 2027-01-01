"""Shared real-window inputs for the editor tools, using only the Unity contract fixture."""
import argparse
import json
from pathlib import Path
import sys
import time
import uuid

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tests/python"))
import engine_paths
from editor_test_host import EditorHost
from studio_window_menu import open_plugin_panel
from test_editor_publish_receipt import screenshot

sys.path.insert(0, str(ENGINE / "tests/importers/unity"))
from test_unity_wizard import fixture, compile_project


def arguments():
    parser = argparse.ArgumentParser()
    parser.add_argument("--executable", type=Path, default=engine_paths.BUILD/"AzureRender.exe")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=False)
    return args.executable.resolve(strict=True), args.output


def project(root, plugins, scene="Mechanism"):
    source = fixture(root/"Unity Source")
    project = root/"workspace"
    compile_project(source, f"Assets/{scene}.unity", project, True)
    manifest = project/"project.azureproject"
    item = json.loads(manifest.read_bytes())
    item["plugins"] = plugins
    manifest.write_text(json.dumps(item, ensure_ascii=False, indent=2), encoding="utf-8")
    return source, manifest


def wait_for(host, predicate, seconds=30):
    deadline = time.monotonic()+seconds
    while True:
        state = host.workspace()
        assert not state["uiErrors"], state["uiErrors"]
        if predicate(state):
            return state
        if time.monotonic() >= deadline:
            raise AssertionError(f"Timed out, see {host.output}/evidence.json")
        host.frames(2)


def focus(host, panel, widget):
    state = host.workspace()
    if not state["panels"][panel]["open"]:
        open_plugin_panel(host, panel)
        state = host.workspace()
    assert state["panels"][panel]["open"], state["panels"][panel]
    if widget not in state["widgets"]:
        host.click("tab."+panel)
    assert widget in host.workspace()["widgets"], panel


def enter(host, target, value):
    host.click(target)
    host.call("input", event=dict(action="text", text=str(value)))
    host.frames(4)


def capture(host, label):
    shot = screenshot(host, label+"-"+uuid.uuid4().hex[:8], keep_pointer=True)
    return shot.name


def report(root, value):
    (root/"summary.json").write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(value, ensure_ascii=False))
