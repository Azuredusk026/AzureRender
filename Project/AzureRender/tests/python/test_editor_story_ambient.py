"""Replay an authored streaming ambience across a round trip in the Windows Player."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import secrets
import subprocess
import time

from editor_test_host import EditorHost
from run_playable_long_run import NativeWindow
from test_editor_story_choice import digest, prepare, read, save
from validation_endpoint import exchange


def held(path):
    """An exclusive read succeeds exactly when the stream has released this file."""
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    open_file = kernel.CreateFileW
    open_file.argtypes = (wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                          wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE)
    open_file.restype = wintypes.HANDLE
    handle = open_file(str(path), 0x80000000, 0, None, 3, 0, None)
    if handle == wintypes.HANDLE(-1).value:
        error = ctypes.get_last_error()
        if error == 32:  # ERROR_SHARING_VIOLATION
            return True
        raise ctypes.WinError(error)
    if not kernel.CloseHandle(wintypes.HANDLE(handle)):
        raise ctypes.WinError(ctypes.get_last_error())
    return False


def round_trip(player, project, output, sources, expected):
    output.mkdir()
    endpoint = output / "endpoint.json"
    token = secrets.token_hex(32)
    command = [player, "--project", project, "--width", "640", "--height", "360",
               "--validation-token-env", "AZURE_AMBIENT_TOKEN", "--validation-endpoint", endpoint,
               "--runtime-report", output / "runtime.json"]
    samples = []
    assert not any(held(path) for path in sources)
    with (output / "player.log").open("wb") as log:
        process = subprocess.Popen(command, env=dict(os.environ, AZURE_AMBIENT_TOKEN=token),
                                   cwd=output, stdout=log, stderr=subprocess.STDOUT,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            deadline = time.monotonic() + 60
            while not endpoint.is_file():
                assert process.poll() is None and time.monotonic() < deadline, "Player startup"
                time.sleep(.05)
            address = read(endpoint)

            def call(op, **fields):
                reply = exchange(address, token, dict(op=op, **fields))
                assert reply["passed"], reply
                return reply.get("value")

            for revision, (scene, key) in enumerate([("menu", None), ("echo", 49),
                                                     ("menu", 82), ("echo", 49)], 1):
                if key:
                    for down in (True, False):
                        call("input", domain="game", event=dict(action="key", key=key, down=down))
                        call("wait-frames", frames=3)
                deadline = time.monotonic() + 25
                while True:
                    state = json.loads(call("query", name="game.state"))
                    assert not state["presentationErrors"] and not state["scriptErrors"] and not state["loadError"], state
                    if (state["levelReference"] == f"assets:/{scene}.azurelevel"
                            and not state["loading"]):
                        break
                    assert time.monotonic() < deadline, state
                    time.sleep(.05)
                call("wait-frames", frames=5)
                state = json.loads(call("query", name="game.state"))
                if samples:
                    assert state["levelRevision"] == samples[-1]["runtimeRevision"] + 1, state
                occupied = [path.name for path in sources if held(path)]
                wanted = [expected.name] if scene == "echo" else []
                assert occupied == wanted, (revision, occupied, wanted)
                if wanted:
                    assert state["audioStarts"] > 0, state
                samples.append(dict(scene=scene, visit=revision, runtimeRevision=state["levelRevision"], audioStarts=state["audioStarts"],
                                    held=occupied, released=[p.name for p in sources if p.name not in occupied]))
                save(output / "observations.json", samples)
        finally:
            if process.poll() is None:
                window = NativeWindow(process.pid)
                if window.find():
                    window.close()
                else:
                    process.terminate()
                try:
                    process.wait(timeout=45)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
        assert process.returncode == 0
    assert not any(held(path) for path in sources)
    log = (output / "player.log").read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log and "Validation Error" not in log
    report = read(output / "runtime.json")
    assert report["levelRevision"] == 4 and report["scene"] == "echo" and report["uiDrawCalls"] > 0
    assert not report["scriptErrors"] and not report["presentationErrors"]
    return samples


def select_source(host):
    host.edit("document.open", path="assets:/echo.azurelevel")
    host.frames()
    host.edit("node.select", id="observer")


def saved_binding(project):
    level = read(project.parent / "assets/echo.azurelevel")
    node = next(node for node in level["nodes"] if node["id"] == "observer")
    return node["components"]["azure.audio-source"]["data"]


def run(engine, tone, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    project = prepare(root)
    assets = project.parent / "assets"
    # Repeating a complete ADTS stream preserves its packet boundaries.
    tracks = [assets / "original.aac", assets / "replacement.aac"]
    for track, repetitions in zip(tracks, (36, 41)):
        track.write_bytes(tone.read_bytes() * repetitions)
    editor = engine / "bin/AzureRender.exe"
    player = engine / "bin/AzurePlayer.exe"
    with EditorHost(editor, project, root / "setup") as host:
        host.edit("script.attach", node="observer", asset="assets:/choice.lua")
        host.click("save")
        select_source(host)
        ids = [host.edit("asset.inspect", asset="assets:/" + track.name)["id"] for track in tracks]
        assert ids[0] != ids[1]
        host.edit("component.add", type="azure.audio-source")
        host.edit("component.fields", type="azure.audio-source",
                  values=dict(asset=ids[0], autoplay=True, enabled=True, loop=True, volume=.25))
        host.click("save")
        assert not host.workspace()["dirty"]
    before = saved_binding(project)
    assert before["asset"] == ids[0]
    baseline = round_trip(player, project, root / "baseline", tracks, tracks[0])
    with EditorHost(editor, project, root / "replace") as host:
        select_source(host)
        host.edit("component.field", type="azure.audio-source", field="asset", value=ids[1])
        assert host.workspace()["dirty"]
        host.click("save")
        assert not host.workspace()["dirty"]
    after = saved_binding(project)
    assert after == dict(before, asset=ids[1])
    scene = assets / "echo.azurelevel"
    saved = digest(scene)
    with EditorHost(editor, project, root / "reopen") as host:
        select_source(host)
        assert host.edit("asset.inspect", asset=ids[1])["id"] == ids[1]
        assert not host.workspace()["dirty"]
    assert digest(scene) == saved
    result = round_trip(player, project, root / "replaced", tracks, tracks[1])
    save(root / "summary.json", dict(before=before, after=after, sceneSha256=saved, baseline=baseline,
         replaced=result, tracks={p.name: digest(p) for p in tracks}, inputSha256=digest(tone),
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("install", "tone", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    run(args.install.resolve(), args.tone.resolve(), args.output.resolve())
