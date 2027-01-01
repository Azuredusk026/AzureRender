"""Open a standalone Night Beacon copy and walk from the project center to the shipped Player.

Run with --install INSTALL --output FRESH_DIRECTORY. The three phases can run
in successive dispatch jobs against that same directory. An earlier receipt is
required and its inputs are checked before continuing.
"""
import argparse
import ctypes
import json
import math
import os
from pathlib import Path
import re
import sys
import time
import unittest
import wave
from xml.etree import ElementTree

import engine_paths
from editor_test_host import EditorHost
from studio_window_menu import open_plugin_panel
from fixtures.player_session import playing
from test_editor_publish_receipt import click_visible, digest, fill, open_panel, screenshot, wait_job
from test_gui_delivery_flow import NativeUI
from studio_examples import stage_example

sys.path.insert(1, str(engine_paths.TESTS.parent))
from ui_editor.test_window import drag, measure


EXAMPLE = "studio-starter"
PROJECT = "夜航测试"
PLUGINS = {"narrative", "ui-editor", "animator-graph", "audio-mixer"}
BUSES = ("BGM", "Ambient", "Voice", "SFX")
OPENING = "七号浮标收到两次呼叫。请为雾中的船只点亮信标。"
CHOICE = "1   给渡船点亮岸灯"
ENTRY = "project.azureproject"
SOURCE = engine_paths.ROOT / "examples" / EXAMPLE


def read(path):
    return json.loads(path.read_bytes())


def write(path, report):
    path.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def files(root):
    return {p.relative_to(root).as_posix(): digest(p) for p in root.rglob("*")
            if p.is_file() and p.suffix != ".azmeta"
            and not {".azure", "__pycache__"}.intersection(p.relative_to(root).parts)}


def announce(message):
    print(message, flush=True)


class StudioStarterSources(unittest.TestCase):
    """Fast discovery checks for the unmodified example, independent of the installed UI run."""

    def test_catalog_and_controls(self):
        self.assertLess(sum((SOURCE / name).stat().st_size for name in files(SOURCE)), 3 * 1024 * 1024)
        catalog = read(SOURCE.parent / "project-templates.json")["templates"]
        self.assertEqual([t["id"] for t in catalog], ["empty-3d", "empty-2d"])
        self.assertTrue(all(t[k] for t in catalog for k in ("label", "labelEn", "description", "descriptionEn")))
        config = read(SOURCE / ENTRY)
        self.assertEqual({p if isinstance(p, str) else p["id"] for p in config["plugins"]}, PLUGINS)
        hud = ElementTree.parse(SOURCE / "assets/hud.rml")
        ids = [node.get("id") for node in hud.iter() if node.get("id")]
        self.assertEqual(len(ids), len(set(ids)))
        for button in hud.iter("button"):
            self.assertIn(button.get("data-action"), config["runtime"]["input"])

    def test_pcm_routes(self):
        preset = read(SOURCE / "assets/Mix.azuremix")["buses"]
        nodes = read(SOURCE / "assets/beacon.azurelevel")["nodes"]
        sources = {n["id"]: n["components"] for n in nodes if "azure.audio-source" in n["components"]}
        self.assertEqual(set(sources), set(BUSES))
        for name, components in sources.items():
            mix = components["azure.audio-mix"]["data"]
            self.assertEqual((mix["master"], mix["gain"]), (preset["Master"]["gain"], preset[name]["gain"]))
            source = components["azure.audio-source"]["data"]
            self.assertEqual(source["asset"], f"assets:/{name.lower()}.wav")
            with wave.open(str(SOURCE / "assets" / (name.lower() + ".wav"))) as wav:
                self.assertEqual((wav.getnchannels(), wav.getframerate(), wav.getsampwidth()), (1, 16000, 2))
                self.assertTrue(0 < wav.getnframes() < wav.getframerate())
                self.assertTrue(any(wav.readframes(wav.getnframes())))


class CenterEditor(EditorHost):
    """Reuse the authenticated connection of the project center's own process."""

    def __init__(self, ui, executable):
        self.executable = executable
        self.output = ui.output
        self.token = ui.token
        self.endpoint = read(ui.endpoint_path)
        self.evidence = []
        assert ui.window.find()
        ui.window.hide()
        assert ui.window.resize(1920, 1080), ui.window.extent()
        self.frames(12)


def buses(mixer):
    return {name: {k: v for k, v in bus.items() if k not in ("peak", "rms", "hold")}
            for name, bus in mixer["buses"].items()}


class History:
    """Check panel visibility and all four document owners at every history boundary."""

    def __init__(self, host, assets):
        self.host = host
        self.assets = assets
        self.document = host.workspace()["document"]["documentId"]
        self.steps = []
        self.writes = files(assets)
        self.states = [self.snapshot()]

    def settled_workspace(self):
        # Saved files are picked up by the content browser on a 300 ms poll.
        # Wait through a scan before issuing versioned reads. Never retry an edit.
        writes = files(self.assets)
        changed = writes != self.writes
        start = time.monotonic()
        while True:
            state = self.host.workspace()
            elapsed = time.monotonic() - start
            if (not changed or elapsed >= .35) and not state["contentNavigation"]["statistics"]["refreshing"]:
                self.writes = writes
                return state
            assert elapsed < 10, "Content refresh did not finish"
            self.host.frames(4)

    def open_panel(self, panel):
        previous = self.states[-1]["panels"]
        assert panel not in previous
        open_plugin_panel(self.host, panel)
        self.record("open " + panel, "panels")
        assert self.states[-1]["panels"] == previous | {panel}

    def snapshot(self):
        state = self.settled_workspace()
        assert set(state["plugins"]) == PLUGINS and not state["uiErrors"], state["uiErrors"]
        assert state["document"]["documentId"] == self.document
        assert state["storySource"]["bound"] and not state["storySource"]["diagnostic"]
        graph, mixer = state["animatorGraph"], state["audioMixer"]
        assert not graph["error"] and not mixer["error"] and not mixer["listening"]
        story = self.assets / "story.azluadata"
        assert self.host.edit("story.describe")["document"] == read(story)["value"]
        return {
            "panels": {name for tools in state["toolGroups"].values() for name in tools
                       if state["panels"][name]["open"]},
            "story": digest(story),
            "hud": self.host.edit("ui.describe")["nodes"],
            "graph": (self.host.edit("animator.describe")["graph"] if graph["opened"]
                      else read(self.assets / "pip.azureanim")),
            "mix": buses(mixer),
        }

    def record(self, label, owner):
        self.host.frames(3)
        after = self.snapshot()
        changed = {key for key in after if after[key] != self.states[-1][key]}
        assert changed == {owner}, (label, changed)
        self.steps.append(label)
        self.states.append(after)
        announce(label)

    def replay(self):
        before = files(self.assets)
        del before["story.azluadata"]  # Story commands persist during undo. The other editors save explicitly.
        for action, expected in (("undo", self.states[-2::-1]), ("redo", self.states[1:])):
            for i, reference in enumerate(expected):
                self.host.edit("history." + action)
                self.host.frames(3)
                current = self.snapshot()
                wrong = [k for k in reference if current[k] != reference[k]]
                assert not wrong, (action, i, wrong)
                assert {k: v for k, v in files(self.assets).items() if k != "story.azluadata"} == before
            announce(f"{action} x {len(expected)}")


def check_story(host):
    report = host.edit("story.check")
    assert report["nodes"] == report["reachable"] == 7 and not report["errors"] and not report["warnings"], report
    return {k: report[k] for k in ("nodes", "reachable", "errors", "warnings")}


def edit_story(host, history):
    history.open_panel("story-writing")
    target = "story.dialogue"
    # Scroll the inspector column, avoiding the graph's independent zoom wheel.
    for _ in range(8):
        state = host.workspace()
        x, y, w, h = state["widgets"][target]
        left, top, width, height = state["panels"]["story-writing"]["rect"]
        if top + 24 <= y and y + h <= top + height:
            break
        host.call("input", event=dict(action="mouse", target="panelrect.story-writing",
                                      offset=[x + w / 2 - left - width / 2, 0], down=False))
        host.frames()
        host.call("input", event=dict(action="wheel", y=-1 if y >= top + 24 else 1))
        host.frames()
    else:
        raise AssertionError("Dialogue field is clipped")
    path = history.assets / "story.azluadata"
    expected = read(path)
    nodes = {n["id"]: n for n in expected["value"]["nodes"]}
    fill(host, target, OPENING)
    host.click("save")
    nodes["start"]["text"] = OPENING
    assert read(path) == expected
    history.record("opening", "story")
    host.edit("story.node.patch", node="route", field="choiceText", choice=0, value=CHOICE)
    nodes["route"]["choices"][0]["text"] = CHOICE
    assert read(path) == expected
    history.record("coast choice", "story")
    screenshot(host, "studio-story")
    return check_story(host)


def edit_hud(host, history):
    assets = history.assets
    path = assets / "hud.rml"
    original = path.read_bytes()
    for panel in ("ui-hierarchy", "ui-inspector", "ui-palette"):
        history.open_panel(panel)
    host.edit("ui.select", id="status-bar")
    host.edit("ui.canvas", enabled=True, snap=False, width=1280, height=720)
    host.click("mode.Hand")
    previews = []
    for language, strings in read(assets / "bindings.json")["languages"].items():
        for length in ("normal", "long"):
            host.edit("ui.mock", file="assets:/bindings.json", language=language, length=length, enabled=True)
            host.frames()
            copy = strings["normal"] | strings[length]
            visible = {n["id"]: n for n in measure(host)["nodes"] if n["visible"]}
            for key, binding in (("line", "line"), ("status", "status"), ("vn-save", "save"), ("vn-load", "load")):
                assert visible[key]["text"] == copy[binding], (language, length, key, visible[key]["text"])
            assert not [k for k, n in visible.items()
                        if n["clipped"] or n["outside"] or n["overflowX"] or n["overflowY"]]
            previews.append(language + "/" + length)
    assert len(previews) == 4
    screenshot(host, "studio-bindings")
    host.edit("ui.mock", file="")
    host.edit("ui.save")
    assert path.read_bytes() == original
    host.frames()
    move = drag(host, "ui.selection", [36, 16])
    assert all(abs(a - b - d) <= 2 for a, b, d in zip(move["end"], move["start"], (36, 16, 0, 0))), move
    assert path.read_bytes() == original
    host.click("tab.ui-hierarchy")
    host.click("ui.save")
    history.settled_workspace()
    assert not host.edit("ui.describe")["dirty"]
    changed = path.read_bytes()
    tag = rb'<div [^>]*id="status-bar"[^>]*>'
    assert original != changed and re.sub(tag, b"", original) == re.sub(tag, b"", changed)
    host.edit("ui.canvas", enabled=False)
    history.record("HUD drag", "hud")
    return dict(previews=previews, move=move)


def edit_graph(host, history):
    history.open_panel("animator-graph")
    host.click("animator.overflow")
    host.click("animator.expand")
    host.click("animator.overflow")
    host.click("animator.bound")
    status = host.workspace()["animatorGraph"]
    assert status["asset"] == "assets:/pip.azureanim" and status["node"] == "pip"
    assert (status["layers"], status["clips"], status["joints"]) == (2, 5, 2), status
    host.click("animator.layer.1")
    host.click("animator.edge.0")
    path = history.assets / "pip.azureanim"
    expected = read(path)
    rule = expected["graphLayers"][0]["graph"]["transitions"][0]
    assert (rule["from"], rule["to"]) == ("Blink", "Flash")
    assert rule["conditions"] == [dict(parameter="phase", op=">", value=0)]
    rule["conditions"][0]["value"] = 1
    host.edit("animator.transition.patch", layer=1, index=0, fields={"conditions": rule["conditions"]})
    host.frames()
    host.click("animator.save")
    assert read(path) == expected
    history.record("Visor threshold", "graph")
    screenshot(host, "studio-graph")
    host.click("animator.overflow")
    host.click("animator.expand")
    return rule


def edit_mix(host, history):
    host.edit("node.select", id="BGM")
    history.open_panel("audio-mixer")
    host.click("audio.overflow")
    host.click("audio.expand")
    assert not host.workspace()["audioMixer"]["voices"]
    path = history.assets / "Mix.azuremix"
    expected = read(path)["buses"]
    host.click("audio.overflow")
    host.click("audio.load")
    assert buses(host.workspace()["audioMixer"]) == expected
    history.record("load preset", "mix")
    for name in BUSES:
        host.edit("mixer.add", node=name, bus=name, loop=True)
    meters = host.edit("mixer.transport", action="step", frames=2400)
    assert [(v["node"], v["bus"]) for v in meters["voices"]] == [(n, n) for n in BUSES]
    for name in (*BUSES, "Master"):
        bus = meters["buses"][name]
        assert bus["peak"] >= bus["rms"] > 0, (name, bus)
    host.click("audio.BGM.select")
    for down, offset in ((False, 0), (True, 0), (True, -22), (False, -22)):
        host.call("input", event=dict(action="mouse", target="audio.BGM.fader", down=down, offset=[0, offset]))
        host.frames(3)
    gain = host.workspace()["audioMixer"]["buses"]["BGM"]["gain"]
    assert gain > expected["BGM"]["gain"], gain
    expected["BGM"]["gain"] = gain
    host.click("audio.save")
    assert read(path)["buses"] == expected
    history.record("BGM fader", "mix")
    screenshot(host, "studio-mixer")
    history.replay()
    restored = host.workspace()["audioMixer"]
    assert not restored["dirty"] and restored["preset"] == "assets:/Mix.azuremix", restored
    assert buses(restored) == read(path)["buses"]
    before = host.query("document.contentHash")
    host.click("audio.apply")
    host.click("audio.confirmApply")
    applied = host.query("document.contentHash")
    assert applied != before
    for command, expected_hash in (("undo", before), ("redo", applied)):
        host.edit("history." + command)
        assert host.query("document.contentHash") == expected_hash
        assert history.snapshot() == history.states[-1]
    history.steps.append("apply BGM to scene")
    host.edit("document.save")
    scene = read(history.assets / "beacon.azurelevel")
    for node in scene["nodes"]:
        if node["id"] in BUSES:
            mix = node["components"]["azure.audio-mix"]["data"]
            assert mix["gain"] == expected[node["id"]]["gain"] and mix["master"] == expected["Master"]["gain"]
    host.click("audio.overflow")
    host.click("audio.expand")
    return dict(gain=gain, rms={k: meters["buses"][k]["rms"] for k in (*BUSES, "Master")})


def edit(install, output, source, original):
    project = output / PROJECT
    executable = install / "bin/AzureRender.exe"
    ctypes.WinDLL("user32").SetProcessDPIAware()
    with NativeUI(executable, output / "config", output / "editor", replay=True) as ui:
        path = stage_example(source, project)
        ui.click("center.open.tab")
        ui.fill("center.open.path", str(path))
        ui.snapshot("example-selected")
        ui.click("center.open")
        ui.until(lambda s: s.get("phase") == "Editor" and ui.endpoint_path.is_file(), timeout=100)
        host = CenterEditor(ui, executable)
        created, template = read(project / ENTRY), read(source / ENTRY)
        assert created["name"] == PROJECT and created["id"] != template["id"]
        assert all(created[k] == template[k] for k in ("runtime", "plugins", "mounts", "startupScene"))
        copied = files(project)
        assert all(copied[p] == sha for p, sha in original.items() if p != ENTRY)
        announce(f'project center -> editor {ui.process.pid}')
        state = host.workspace()
        assert set(state["toolGroups"]) == PLUGINS
        assert all(not state["panels"][name]["open"] for tools in state["toolGroups"].values() for name in tools)
        history = History(host, project / "assets")
        report = dict(pid=ui.process.pid, document=history.document, projectId=created["id"])
        report["story"] = edit_story(host, history)
        report["hud"] = edit_hud(host, history)
        report["transition"] = edit_graph(host, history)
        report["mix"] = edit_mix(host, history)
        report["undoRedo"] = history.steps
        for tab in ("story-writing", "ui-hierarchy", "animator-graph", "audio-mixer"):
            host.click("tab." + tab)
            assert history.snapshot() == history.states[-1], tab
        state = host.workspace()
        assert not any((state["dirty"], host.edit("ui.describe")["dirty"],
                        state["animatorGraph"]["dirty"], state["audioMixer"]["dirty"]))
        assert check_story(host) == report["story"]
        ui.close()
    log = (output / "editor/process.log").read_text(encoding="utf-8", errors="replace")
    assert "Allocator after unload: buffers=0 images=0" in log and "[error]" not in log, log[-900:]
    edited = files(project)
    changed = {p for p in original if p != ENTRY and edited[p] != original[p]}
    assert changed == {"assets/" + name for name in ("story.azluadata", "hud.rml", "pip.azureanim",
                                                     "Mix.azuremix", "beacon.azurelevel")}, changed
    return dict(**report, inputs=edited, changes=sorted(changed))


def verify_delivery(package, edited, receipt):
    manifest = package / "game_manifest.json"
    assert digest(manifest) == receipt["manifestSha256"]
    game = read(manifest)
    assert game["projectId"] == edited["projectId"] == receipt["projectId"]
    assert game["entry"] == receipt["entry"] == PROJECT + ".exe" and (package / game["entry"]).is_file()
    assert game["project"] == "game/project.azureproject"
    assert receipt["previewFrames"] == 4
    assert receipt["previewSha256"] == digest(package / "captures/publish-preview.png")
    assert len(game["files"]) == receipt["files"] and sum(f["size"] for f in game["files"]) == receipt["bytes"]
    listed = {f["path"]: f["sha256"] for f in game["files"]}
    assert len(listed) == receipt["files"]
    for name, sha in listed.items():
        path = (package / name).resolve(strict=True)
        assert path.is_relative_to(package) and digest(path) == sha, name
        assert not name.startswith(("share/AzureRender/tools/", "share/AzureRender/examples/"))
    assert "share/AzureRender/assets_public/narrative/gameplay.lua" in listed
    assert listed["bin/AzurePlayer.exe"] == edited["binaries"]["AzurePlayer.exe"]
    for name, sha in edited["inputs"].items():
        if name.startswith("assets/"):
            assert listed["game/" + name] == sha, name
    assert listed["GAME-GUIDE.md"] == edited["inputs"]["GAME-GUIDE.md"]
    return game


def check_public_inventory(install, game):
    # This scene has neither imported example roots nor a worldEnvironment.studioLight.
    # The world library is pruned separately from the public example counters.
    share = install / "share/AzureRender"
    public = share / "assets_public"
    roots = read(share / "tools/public-examples.json")["roots"]
    omitted = tuple(root + "/" for root in roots)
    sizes, expected = [], {}
    prefix = "share/AzureRender/assets_public/"
    for path in public.rglob("*"):
        if not path.is_file() or (path.suffix == ".azmeta" and not path.with_suffix("").is_file()):
            continue
        name = path.relative_to(public).as_posix()
        if name.startswith(omitted):
            sizes.append(path.stat().st_size)
        elif not name.startswith("studiolights/world/"):
            expected[prefix + name] = digest(path)
    assert game["publicExamples"] == dict(schemaVersion=1, pinned=[], referenced=[], omitted=sorted(roots),
                                          omittedFiles=len(sizes), omittedBytes=sum(sizes))
    actual = {r["path"]: r["sha256"] for r in game["files"] if r["path"].startswith(prefix)}
    assert actual == expected, sorted(k for k in actual.keys() | expected.keys() if actual.get(k) != expected.get(k))


def publish(install, output, edited):
    project, package = output / PROJECT, output / "Windows"
    package.mkdir()
    with EditorHost(install / "bin/AzureRender.exe", project / ENTRY, output / "publisher",
                    startup_timeout=100) as host:
        assert check_story(host) == edited["story"]
        assert not host.workspace()["uiErrors"]
        host.edit("mixer.load", path="assets:/Mix.azuremix")
        assert buses(host.workspace()["audioMixer"]) == read(project / "assets/Mix.azuremix")["buses"]
        assert Path(open_panel(host)["build"]["install"]) == install
        fill(host, "output.path", package)
        click_visible(host, "project.build.test-launch")
        click_visible(host, "project.build.filter-examples")
        setup = host.workspace()["build"]
        assert setup["testLaunch"] and setup["filterExamples"] and not setup["replace"]
        screenshot(host, "studio-setup")
        click_visible(host, "project.build")
        receipt = wait_job(host, "publish", package, "studio-publish")
        game = verify_delivery(package, edited, receipt)
        check_public_inventory(install, game)
        click_visible(host, "project.build.verify")
        verified = wait_job(host, "verify", package, "studio-verify")
        assert receipt["manifestSha256"] == verified["manifestSha256"]
        assert receipt["previewSha256"] == verified["previewSha256"]
        assert not host.workspace()["uiErrors"]
    startup = (package / "captures/game-startup.log").read_text("utf-8", errors="replace")
    assert "Rendered frames: 4" in startup and "Allocator after unload: buffers=0 images=0" in startup
    assert "[error]" not in startup and "VUID-" not in startup
    return dict(passed=True, receipt=receipt, verified=verified["passed"])


class Watch:
    """Assert the live scene and both skeletal tracks, independently of the save data."""

    def __init__(self):
        self.trace = dict(steps=[], images={})

    def ready(self, window, call):
        self.trace["pid"] = window.pid
        self.call = call

    def observe(self, state):
        assert not state["loading"] and state["levelReference"] == "assets:/beacon.azurelevel"
        assert self.trace.setdefault("revision", state["levelRevision"]) == state["levelRevision"]
        assert not (state["scriptErrors"] or state["presentationErrors"] or state["loadError"])
        self.starts = state["audioStarts"]

    def phase(self, label, clip):
        # In the edited graph Talk no longer activates Flash. React still does.
        visor = "Flash" if clip == 2 else "Blink"
        deadline = time.monotonic() + 6
        while True:
            self.call("wait-frames", frames=4)
            state = json.loads(self.call("query", name="game.state"))
            self.observe(state)
            body, = state["animations"]
            layer, = body["layers"]
            assert body["node"] == "pip" and layer["id"] == "Visor" and layer["weight"] == 1
            if (body["clip"] == clip and layer["state"] == visor
                    and [(s["clip"], s["weight"]) for s in body["samples"]] == [(clip, 1)]
                    and [(s["clip"], s["weight"]) for s in layer["samples"]] == [(4 if clip == 2 else 3, 1)]):
                break
            assert time.monotonic() < deadline, (label, body)
        shot = self.snap(label + ".png")
        self.trace["images"][label] = digest(shot)
        self.trace["steps"].append(dict(label=label, clip=clip, visor=visor, frame=state["frame"],
                                        audioStarts=self.starts))
        announce(f"{label} {clip}/{visor} audio={self.starts}")
        return shot

    def audio(self, expected):
        def query():
            return json.loads(self.call("query", name="game.audioMix"))

        first = query()
        self.call("wait-frames", frames=7)
        mix = query()
        assert set(mix) == set(BUSES) and self.starts == 2, mix
        for name, voice in mix.items():
            assert voice["gain"] == expected[name]["gain"] and voice["master"] == expected["Master"]["gain"]
            assert voice["enabled"] and not voice["muted"]
            assert math.isclose(voice["target"], .32 * voice["master"] * voice["gain"], rel_tol=1e-5)
            assert voice["playing"] == (name in ("BGM", "Ambient")), (name, voice)
            if voice["playing"]:
                assert voice["position"] != first[name]["position"], (name, first[name], voice)
        self.trace["mix"] = mix

    def hit(self, target):
        before = self.starts
        self.click(target)
        sounds = {"vn-next": 1, "pulse-short": 1, "pulse-long": 1, "clear": 1, "transmit": 2}
        assert self.starts == before + sounds.get(target, 0), (target, before, self.starts)


def checkpoint(profile, expected_id, node, power=0):
    path, = profile.glob("project-*/save-narrative2-*.json")
    assert bytes.fromhex(path.parent.name.removeprefix("project-")).decode() == expected_id
    envelope = read(path)["payload"]
    assert envelope["version"] == 2 and envelope["scope"] == dict(
        director="director", program="beacon", slot="manual")
    slot = envelope["checkpoint"]
    story = slot["story"]
    assert not slot["signals"] and not slot["invocations"]
    assert story["program"] == "beacon" and story["revision"] == 1 and not story["finished"]
    assert [f["position"]["node"] for f in story["frames"]] == [node], story
    if node == "harbor":
        assert slot["work"] == [dict(frame=0, module="radio", type="OpenMiniCheck", state=dict(count=1, power=1))]
        assert story["board"] == dict(locked=False, power=0) and not story["result"]
    else:
        assert not slot["work"] and story["resultType"] == "OpenMiniCheck", slot
        assert story["result"] == story["board"] == dict(power=power, locked=node != "static"), story
    return slot


def inspect_pixels(images, badge):
    from PIL import Image, ImageChops

    def region(name, box):
        with Image.open(images[name]) as screen:
            assert screen.size == (1280, 720)
            return screen.crop(box).convert("RGB")

    x, y = map(round, badge[:2])
    # The badge rim must have followed the actual drag, including in the shipped game.
    rim = region("opening", (x - 2, y + 22, x + 4, y + 40))
    assert sum(n for n, (r, g, b) in rim.getcolors() if r > 215 and g > 140 and b < 145) > 15
    panel = (102, 525, 1180, 668)
    assert region("opening", panel).tobytes() == region("preview", panel).tobytes()
    assert region("suspended", panel).tobytes() == region("restored", panel).tobytes()
    counts = {}
    for label, box, threshold in (("ferry", (45, 210, 350, 310), 1400),
                                  ("comet", (760, 74, 942, 228), 450)):
        baseline = region("opening", box)
        for name in ("static", "ferry", "comet"):
            diff = ImageChops.difference(baseline, region(name, box))
            count = sum(diff.getchannel("R").histogram()[100:])
            if name == label:
                assert count > threshold, (label, count)
                counts[label] = count
            else:
                assert count < 12, (label, name, count)
    return counts


def play(output, edited):
    package = output / "Windows"
    profile = output / "profile"
    profile.mkdir()
    project_id = edited["projectId"]
    expected = read(package / "game/assets/Mix.azuremix")["buses"]
    assert expected["BGM"]["gain"] == edited["mix"]["gain"]
    images = {"preview": package / "captures/publish-preview.png"}
    saves, processes = {}, []

    def launch(name, watch):
        processes.append(watch.trace)
        return playing(package / "bin/AzurePlayer.exe", package / "game" / ENTRY, package / "share/AzureRender",
                       profile, output / name, on_ready=watch.ready, on_state=watch.observe,
                       player_args=("--game-ui-scale", "1"), startup_timeout=100)

    first = Watch()
    with launch("outbound", first) as (first.click, _, _, first.snap):
        images["opening"] = first.phase("opening", 0)
        first.audio(expected)
        first.hit("vn-next")
        first.phase("route", 1)
        first.hit("route-1")
        first.hit("pulse-short")
        images["suspended"] = first.phase("suspended", 0)
        first.hit("vn-save")
        saves["suspended"] = checkpoint(profile, project_id, "harbor")
        for action in ("pulse-long", "pulse-long", "transmit"):
            first.hit(action)
        first.phase("missed", 1)
        first.hit("vn-load")
        first.phase("resumed", 0)
        first.hit("vn-save")
        assert checkpoint(profile, project_id, "harbor") == saves["suspended"]

    second = Watch()
    with launch("return", second) as (second.click, press, _, second.snap):
        second.phase("restarted", 0)
        second.audio(expected)
        second.call("input", domain="game", event=dict(action="focus", focused=True))
        second.call("wait-frames", frames=2)
        press(76, domain="game")  # Load the suspended first pulse in a new process.
        images["restored"] = second.phase("restored", 0)
        second.hit("vn-save")
        assert checkpoint(profile, project_id, "harbor") == saves["suspended"]

        for node, power, actions in (
                ("ferry", 4, ("pulse-short", "pulse-long")),
                ("static", 5, ("route-1", "pulse-short", "pulse-long", "pulse-long")),
                ("comet", 6, ("route-2", "pulse-short", "clear", "pulse-long", "pulse-long", "pulse-long"))):
            if node != "ferry":
                second.hit("vn-next")
                second.phase("choice-" + node, 1)
            for action in actions:
                second.hit(action)
            second.phase("tuned-" + node, 0)
            second.hit("transmit")
            images[node] = second.phase(node, 1 if node == "static" else 2)
            second.hit("vn-save")
            saves[node] = checkpoint(profile, project_id, node, power)
            second.click("vn-next")
            second.phase("log-" + node, 0)
            second.hit("again")
        second.phase("new-shift", 0)
    for name in ("outbound", "return"):
        log = (output / name / "stderr.log").read_text("utf-8", errors="replace")
        assert not any(word in log for word in ("[error]", "VUID-", "Validation Error")), log[-900:]
    pixels = inspect_pixels(images, edited["hud"]["move"]["end"])
    return dict(passed=True, projectId=project_id, sessions=processes, checkpoints=saves, pixels=pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--phase", choices=("all", "edit", "publish", "player"), default="all")
    args = parser.parse_args()
    install, output = args.install.resolve(strict=True), args.output.resolve()
    assert not output.is_relative_to(install) and not install.is_relative_to(output)
    os.environ.pop("AZURERENDER_RESOURCE_ROOT", None)
    resources = install / "share/AzureRender"
    build = read(resources / "runtime-build.json")
    assert (build["configuration"], build["platform"], build["architecture"]) == ("Release", "Windows", "x64")
    catalog = read(resources / "examples/project-templates.json")
    assert catalog == read(SOURCE.parent / "project-templates.json")
    assert [t["id"] for t in catalog["templates"]] == ["empty-3d", "empty-2d"]
    source = SOURCE
    original = {p: sha for p, sha in files(source).items() if p not in ("make_assets.py", "README.md")}
    snapshot = files(source)
    binaries = {name: digest(install / "bin" / name) for name in ("AzureRender.exe", "AzurePlayer.exe")}
    if args.phase in ("all", "edit"):
        output.mkdir(parents=True, exist_ok=True)
        assert not any(output.iterdir()), "Use an empty directory for a new project"
        report = edit(install, output, source, original)
        assert files(source) == snapshot
        write(output / "edit.json", dict(**report, passed=True, binaries=binaries, template=original))
    edited = read(output / "edit.json")
    assert edited["passed"] and edited["binaries"] == binaries and edited["template"] == original
    assert files(output / PROJECT) == edited["inputs"], "The edited copy changed between phases"
    if args.phase in ("all", "publish"):
        report = publish(install, output, edited)
        assert files(source) == snapshot and files(output / PROJECT) == edited["inputs"]
        write(output / "publish.json", report)
    if args.phase in ("all", "player"):
        published = read(output / "publish.json")
        assert published["passed"] and published["verified"]
        verify_delivery(output / "Windows", edited, published["receipt"])
        report = play(output, edited)
        assert files(source) == snapshot and files(output / PROJECT) == edited["inputs"]
        write(output / "player.json", report)
    announce(f"PASS {args.phase} {output}")


if __name__ == "__main__":
    main()
