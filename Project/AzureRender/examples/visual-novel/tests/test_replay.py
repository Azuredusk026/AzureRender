"""Run a real, fixed-step host. Each GPU readback is paired with the next pre-draw observation."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import numpy as np
from PIL import Image


SAMPLE = Path(__file__).resolve().parents[1]


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def write(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def target_closure(reply, config, entry):
    targets = {target["id"]: target for target in config["targets"]}
    seen = set()
    pending = [entry["id"]]
    while pending:
        key = pending.pop()
        if key in seen:
            continue
        seen.add(key)
        target = read(reply / targets[key]["jsonFile"])
        pending.extend(dep["id"] for dep in target.get("dependencies", []))
    return sorted(targets[key]["name"] for key in seen)


def build_contract(executable, editor):
    # The File API lists static dependencies that cannot be seen in PE imports.
    # Match the exact executable, including the active multi-config subdirectory.
    for build in (executable.parent, executable.parent.parent):
        reply = build/".cmake/api/v1/reply"
        models = sorted(reply.glob("codemodel-v2*.json"), key=lambda p: p.stat().st_mtime_ns)
        if not models:
            continue
        for config in read(models[-1])["configurations"]:
            for entry in config["targets"]:
                if entry["name"] != executable.stem:
                    continue
                target = read(reply/entry["jsonFile"])
                if not any((build/a["path"]).resolve() == executable for a in target["artifacts"]):
                    continue
                libs = [Path(f["fragment"].strip('"')).name for f in target["link"]["commandFragments"]
                        if f["role"] == "libraries"]
                assert ("AzureRenderHost.lib" if editor else "AzurePlayerHost.lib") in libs
                closure = target_closure(reply, config, entry)
                if not editor:
                    assert {"AzurePlayer", "AzurePlayerHost", "AzureRenderEngine"} <= set(closure), closure
                    for dependency in closure + libs:
                        name = dependency.lower()
                        assert name not in ("azurerender", "azurerender.exe"), dependency
                        assert "imgui" not in name and not name.startswith(
                            ("azureeditor", "azureui", "azurerenderhost", "azuredevtools")), dependency
                return dict(configuration=config["name"], libraries=libs, targets=closure)
    raise AssertionError(f"Missing CMake link evidence for {executable}")


class Replay:
    def __init__(self):
        self.steps = []
        self.actions = []
        self.frame = 1

    def at(self, frame, *ops):
        assert frame >= self.frame
        if frame > self.frame:
            self.steps.append(dict(op="wait-frames", frames=frame-self.frame-1))
        self.steps.extend(ops)
        self.frame = frame + len(ops)

    def shot(self, frame, label):
        self.at(frame, dict(op="screenshot", label=label), dict(op="query", name="render.layered2d"))

    def click(self, frame, target):
        self.at(frame, dict(op="input", domain="game-ui", event=dict(action="click", target=target)))

    def edit(self, frame, operation, **parameters):
        self.actions.append(dict(frame=frame, command="edit", operation=operation, parameters=parameters))

    def preview(self):
        for i, (label, node, seconds) in enumerate([
                ("rest", "pan", 0), ("talk", "pan", .25), ("blink", "pan", .7),
                ("end", "pan", 1), ("signal", "signal", 1)]):
            self.edit(5+4*i, "workbench.sequence.seek", node=node, seconds=seconds)
            self.shot(7+4*i, "seek-"+label)
        for i, (label, values) in enumerate([
                ("normal", dict(layeredView=3)), ("mask", dict(layeredView=4)),
                ("depth", dict(layeredView=5)), ("no-bloom", dict(bloomEnabled=False)),
                ("no-lut", dict(lutContribution=0)), ("no-lens", dict(lensRain=0, lensRipple=0, lensRadius=0)),
                ("no-light", dict(layeredLight=0))]):
            self.edit(25+4*i, "workbench.reset")
            self.edit(25+4*i, "workbench.preview", values=values)
            self.shot(27+4*i, label)
        self.edit(53, "workbench.reset")
        self.shot(55, "restored")
        self.actions.append(dict(frame=58, command="play"))

    def play(self, editor):
        # CaptureReplayService starts the host clock at zero. Play starts on
        # host frame 58, after the editor clock has already started ticking.
        base = 57 if editor else 1
        for frame, label in [(6, "start"), (15, "talk"), (30, "middle"), (42, "blink"), (60, "end")]:
            self.shot(base+frame, label)
        self.click(base+66, "vn-choice-1")
        self.click(base+83, "vn-save")
        self.shot(base+84, "transition")
        self.shot(base+105, "approach")
        self.shot(base+114, "relay")
        self.shot(base+126, "signal")
        self.click(base+129, "vn-load")
        self.shot(base+130, "resumed")
        self.click(base+156, "vn-choice-1")
        self.click(base+222, "vn-choice-2")
        self.shot(base+282, "quiet")
        if editor:
            self.actions.append(dict(frame=base+286, command="stop"))
            self.at(base+290, dict(op="assert", name="editor.playing", equals=False),
                    dict(op="assert", name="editor.dirty", equals=False))
            self.shot(base+294, "after-stop")
            # Hold the shared grade and lens constant. "bypass" is the exact
            # incoming pose at the midpoint, independent of the screen mix.
            self.edit(base+298, "workbench.preview", values=dict(
                bloomEnabled=False, lutContribution=0, exposure=0, lensRain=0, lensRipple=0, lensRadius=0))
            for i, (label, mode, t) in enumerate([
                    ("before", "dissolve", 0), ("bypass", "off", .3), ("dissolve", "dissolve", .3),
                    ("wipe", "wipe", .3), ("black", "black", .3), ("white", "white", .3),
                    ("chromatic", "chromatic", .3), ("after", "dissolve", .6), ("rewind", "wipe", .3)]):
                self.edit(base+300+4*i, "workbench.sequence.seek", node="signal", origin="pan",
                          originTime=1, mode=mode, rule="curtain.png" if mode=="wipe" else "", seconds=t)
                self.shot(base+302+4*i, "screen-"+label)
            self.edit(base+338, "workbench.reset")
            self.edit(base+339, "workbench.sequence.seek", node="signal", origin="", originTime=-1, mode="", rule="", seconds=1)
            self.shot(base+341, "screen-reset")
            self.edit(base+342, "workbench.preview", values=dict(
                bloomEnabled=False, lensRain=0, lensRipple=0, lensRadius=0))
            for i, (mesh, particles, label) in enumerate([
                    (False, False, "rigid"), (True, False, "mesh"), (False, True, "particles"),
                    (True, True, "combined"), (False, False, "rewind")]):
                self.edit(base+344+4*i, "workbench.sequence.seek", node="signal", seconds=1,
                          mesh=mesh, particles=particles)
                self.shot(base+346+4*i, "layers-"+label)
            self.edit(base+364, "workbench.sequence.seek", node="signal", seconds=1, mesh=True, particles=True)
            self.edit(base+365, "workbench.reset")
            self.shot(base+368, "layers-restored")
            for i, (seconds, label) in enumerate([(.65, "approach"), (.8, "relay"), (1, "final")]):
                self.edit(base+370+4*i, "workbench.sequence.seek", node="signal", seconds=seconds)
                self.shot(base+372+4*i, "seek-"+label)
        self.at(self.frame, dict(op="assert", name="engine.screenshots",
                                equals=sum(op["op"]=="screenshot" for op in self.steps)))


def capture(executable, output, editor, configuration):
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        raise FileExistsError(f"Choose a new or empty replay directory: {output}")
    project = output / "project.azureproject"
    shutil.copyfile(SAMPLE / project.name, project)
    assets = output / "assets"
    shutil.copytree(SAMPLE / "assets", assets, ignore=shutil.ignore_patterns("*.azmeta", ".azure"))
    config = output / "config"
    shutil.copytree(SAMPLE / "config", config)
    originals = {path: sha(path) for path in [project, *assets.iterdir(), *config.iterdir()] if path.is_file()}
    replay = Replay()
    if editor:
        replay.preview()
    replay.play(editor)
    write(output / "steps.json", dict(schemaVersion=1, steps=replay.steps))
    command = [executable, "--editor-project" if editor else "--project", project,
               "--resource-root", output, "--width", "1600" if editor else "960",
               "--height", "1024" if editor else "540", "--game-ui-scale", "1",
               "--fixed-frame-step", "--capture-fps", "60", "--smoke-frames", "1",
               "--runtime-report", output/"runtime.json", "--validation-script", output/"steps.json",
               "--validation-report", output/"validation.json", "--gpu-pass-timing",
               "--gpu-timing-output", output/"timing.json"]
    if editor:
        write(output/"actions.json", replay.actions)
        command.extend(["--editor-close-policy", "discard", "--editor-actions", output/"actions.json"])
    else:
        command.extend(["--save-root", output/"profile"])
    env = dict(os.environ, AZURERENDER_EDITOR_CONFIG=str(output/"preferences"), AZURERENDER_EDITOR_DPI="1")
    startup = None
    if os.name == "nt":
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
    write(output/"command.json", list(map(str, command)))
    with (output/"host.log").open("wb") as log:
        result = subprocess.run(command, cwd=output, env=env, startupinfo=startup, stdout=log,
                                stderr=subprocess.STDOUT, timeout=100)
    log = (output/"host.log").read_text(encoding="utf-8", errors="replace")
    assert result.returncode == 0, log[-2500:]
    layer = "enabled" if configuration.lower() == "debug" else "disabled"
    assert "Validation layer: "+layer in log and not any(
        err in log for err in ("Validation Error", "VUID-", "[error]", "[warning][script]")), log[-2500:]
    assert "Allocator after unload: buffers=0 images=0" in log
    assert all(sha(path) == digest for path, digest in originals.items()), "Authoring inputs were modified"
    runtime = read(output/"runtime.json")
    receipt = read(output/"validation.json")
    assert runtime["audioStarts"] >= 2, "Timed audio did not reach the game transport"
    assert receipt["passed"] and len(receipt["steps"]) == len(replay.steps), receipt["steps"][-2:]
    assert runtime["uiDrawCalls"] > 0 and not runtime["scriptErrors"] and not runtime["presentationErrors"]
    bloom = runtime["bloomPyramid"]
    assert bloom["requestedLevels"] == bloom["availableLevels"] == 4 and not bloom["fallback"], bloom
    if editor:
        rejected = [x for x in runtime["editorActions"] if not x["passed"]]
        assert len(runtime["editorActions"]) == len(replay.actions) and not rejected, rejected
        assert not runtime["editorWorkspace"]["uiErrors"] and not runtime["observedScriptErrors"]
        assert runtime["editorWorkspace"]["viewportOverlayPolicies"]["grid"] == "all"
        assert runtime["editStateRestored"] and runtime["editorPlaySteps"] > 0 and not runtime["editorPlaying"]
    else:
        assert "editorWorkspace" not in runtime and runtime["activeScripts"] == 1
        saves = list((output/"profile").glob("*/save-last-platform-v2.json"))
        assert len(saves) == 1
        payload = read(saves[0])["payload"]
        assert payload[:4] == [1, "last-platform", 2, "signal"] and payload[7:9] == [[["clues", 0], ["lit", True]], "pan"], payload
    frames = {}
    clicks = []
    for i, (step, result) in enumerate(zip(replay.steps, receipt["steps"])):
        if step["op"] == "screenshot":
            label = step["label"]
            assert result["value"]["label"] == label and result["value"]["scheduled"]
            frames[label] = json.loads(receipt["steps"][i+1]["value"])
        elif step["op"] == "input":
            assert result["value"]["clicked"] == step["event"]["target"]
            clicks.append(result["value"]["clicked"])
    return runtime, frames, clicks


def measure_scene(images, frames):
    # Match features in the images, independently of the reported camera.
    # The viewport fills its extent and crops the 640x360 canvas symmetrically.
    h, w = images["start"].shape[:2]
    scale = max(w/640, h/360)
    def x(u):
        return round(w*.5+(u-320)*scale)
    def y(v):
        return round(h*.5+(v-180)*scale)
    def feature(name, rect, parallax):
        left, top, right, bottom = rect
        ref = "start"
        if x(right) > w and name == "lamp":
            # A narrow editor viewport reveals the lamp later in the pan.
            ref, left, right = "middle", left-40, right-40
        left, right = max(0, x(left)), min(w, x(right))
        assert right-left > 12, (name, left, right, w)
        band = slice(max(0, y(top)), min(h, y(bottom)), 2)
        def patch(label, offset):
            a = images[label][band, left-offset:right-offset:2, 1]
            return (a-a.mean()) / max(float(a.std()), .001)
        initial = patch(ref, 0)
        scores = [float((initial*patch("end", dx)).mean()) for dx in range(min(left, round(95*scale))+1)]
        observed = int(np.argmax(scores))/scale
        expected = parallax * (frames["end"]["camera"][0] - frames[ref]["camera"][0])
        assert max(scores) > .70 and abs(observed-expected) < 2, (name, observed, expected, max(scores))
        return dict(reference=ref, measured=observed, expected=expected, correlation=max(scores))

    shifts = {name: feature(name, rect, factor) for name, rect, factor in (
        ("sky", (85, 58, 187, 139), .125), ("town", (110, 153, 192, 226), .25),
        ("coat", (275, 31, 386, 108), .5), ("lamp", (550, 90, 599, 163), 1))}
    # Compensate for translation before comparing the mouth and eyes.
    def face(label, region):
        state = frames[label]
        offset = state["poses"]["face"]["offset"][0] - .5*state["camera"][0]
        left, top, right, bottom = region
        return images[label][y(top):y(bottom), x(left)+round(scale*offset):x(right)+round(scale*offset)]
    features = {}
    for a, b, region in [("start", "talk", (316, 159, 338, 177)),
                         ("middle", "blink", (280, 119, 315, 147)),
                         ("end", "signal", (305, 156, 346, 181))]:
        delta = float(np.abs(face(a, region)-face(b, region)).mean())
        assert delta > 8, ("Missing expression", a, b, delta)
        features[b] = delta
    return dict(parallax=shifts, expressions=features)


def inspect(output, editor, runtime, frames):
    images = {}
    def identical(a, b, label):
        delta = np.abs(a-b)
        y, x = np.where(np.any(delta != 0, axis=2))
        if x.size:
            raise AssertionError((label, "changed pixels", x.size, "max", float(delta.max()),
                                  "bounds", (int(x.min()), int(y.min()), int(x.max()), int(y.max()))))
    for label, state in frames.items():
        path = output/"captures"/(label+".png")
        with Image.open(path) as image:
            if editor:
                rect = runtime["editorWorkspace"]["image"]
                x, y, w, h = (round(rect[key]) for key in ("x", "y", "width", "height"))
                assert 0 <= x < x+w <= image.width and 0 <= y < y+h <= image.height, (rect, image.size)
                image = image.crop((x, y, x+w, y+h))
            # Keep only the viewport, not a view retaining the full editor.
            # Signed 16-bit samples represent every RGB8 subtraction exactly.
            pixels = np.asarray(image.convert("RGB"), dtype=np.int16)
        assert pixels.size, ("Empty viewport", label)
        if label == "screen-white":
            # A full-frame flash should have very little spatial contrast.
            assert np.percentile(pixels, 10) > 220, ("Missing flash", float(pixels.mean()))
        else:
            assert pixels.std() > 12, ("Blank viewport", label)
        assert state["active"] and state["post"]["lutDimension"] == 2 and state["post"]["lut"] == "assets:/sunset.azlut", (label, state)
        images[label] = pixels
    for label, variant in [("start",0), ("talk",2), ("middle",0), ("blink",1), ("end",0)]:
        state = frames[label]
        assert state["source"] == "runtime", state
        seconds = state["seconds"]
        t = min(1, seconds)
        assert abs(state["camera"][0] - 80*t*t*(3-2*t)) < .002, state
        assert abs(state["lights"][0][0] - (180+320*t)) < .002, state
        assert state["poses"]["face"]["variant"] == variant, (label, state)
    assert abs(frames["talk"]["camera"][0] - 12.5) < .002, frames["talk"]
    assert abs(frames["middle"]["camera"][0] - 40) < .002, frames["middle"]
    assert abs(frames["end"]["camera"][0] - 80) < .002
    transition = frames["transition"]
    assert transition["transition"]["kind"] == "dissolve" and transition["transition"]["originCamera"] == [80, 0]
    assert transition["transition"] == frames["resumed"]["transition"]
    f = transition["seconds"] / .6
    assert .4 < f < .6, transition
    f = f*f*(3-2*f)
    assert abs(transition["camera"][0] - (80-96*f)) < .002
    assert abs(transition["poses"]["coat"]["offset"][0] - 52*f) < .002
    assert not transition["post"]["lensWeatherFirst"]
    for field in ("seconds", "camera", "poses", "lights", "post"):
        assert transition[field] == frames["resumed"][field], ("Restore mismatch", field, frames["resumed"])
    # Replay re-enters the same node time. The status line changes from Saved to Loaded.
    h = round(images["transition"].shape[0]*.66)
    identical(images["transition"][:h], images["resumed"][:h], "Restore changed the scene")
    # At .65 s the two smooth spans have different durations. At .8 s the
    # pose sits on its key, while the camera is already returning.
    for label, t, variant in [("approach", .65, 3), ("relay", .8, 2)]:
        state = frames[label]
        assert abs(state["seconds"]-t) < .0001 and "transition" not in state, (label, state)
        smooth = lambda u: u*u*(3-2*u)
        cam = smooth((t-.6)/.18) if t < .78 else 1-smooth((t-.78)/.22)
        pose = smooth((t-.6)/.2)
        assert np.allclose(state["camera"], [-16+25*cam, 3*cam], rtol=0, atol=.001), state
        for layer in ("coat", "face"):
            actor = state["poses"][layer]
            assert np.allclose(actor["offset"], [52-14*pose, -4*pose], rtol=0, atol=.001), actor
            assert abs(actor["scale"]-(1+.03*pose)) < .0001, actor
        assert state["poses"]["face"]["variant"] == variant, (label, state)
    signal = frames["signal"]
    assert signal["meshEnabled"] and signal["particlesEnabled"]
    assert set(signal["deform"]) == {"coat", "canal"} and set(signal["motion"]) == {"face", "coat"}
    assert set(signal["particleOpacity"]) == {"drizzle", "fireflies", "maple"}
    assert signal["poses"]["face"]["variant"] == 3 and signal["camera"][0] == -16
    assert signal["post"]["bloomLevels"] == 4 and signal["post"]["lensWeatherFirst"]
    assert abs(signal["post"]["lensRadius"] - 1.6) < .001 and abs(signal["post"]["lensRipple"] - .38) < .001
    assert abs(signal["post"]["lutContribution"] - .82) < .001 and abs(signal["post"]["lensRain"] - .55) < .001
    quiet = frames["quiet"]
    assert all(quiet["poses"][layer]["opacity"] == 0 for layer in ("face", "coat"))
    assert quiet["post"]["lensRain"] == 0 and abs(quiet["poses"]["lamp"]["opacity"]-.12) < .0001
    assert frames["signal"]["poses"]["lamp"]["opacity"] == 1
    changes = {}
    def compare(a, b, minimum):
        # Exclude the dialogue panel. A text or button change cannot satisfy a visual check.
        h = round(images[a].shape[0]*.66)
        changes[b] = float(np.abs(images[a][:h] - images[b][:h]).mean())
        assert changes[b] > minimum, (a,b,changes[b])
    compare("start", "end", 3)
    compare("end", "transition", 3)
    compare("transition", "signal", 3)
    compare("signal", "quiet", 3)
    if editor:
        for label, variant in [("rest",0), ("talk",2), ("blink",1), ("end",0), ("signal",3), ("approach",3), ("relay",2)]:
            state = frames["seek-"+label]
            assert state["source"] == "preview" and state["poses"]["face"]["variant"] == variant, (label, state)
            if label == "rest":
                assert state["seconds"] == state["camera"][0] == 0 and state["lights"][0][0] == 180
                continue
            # Scrubbing evaluates the document in C++, while Play runs the Lua director.
            live = frames[label]
            assert abs(state["seconds"] - live["seconds"]) < .0001, (label, state, live)
            for field in ("camera", "lights"):
                assert np.allclose(state[field], live[field], rtol=0, atol=.002), (label, field, state, live)
            for field in ("poses", "post"):
                assert state[field] == live[field], (label, field, state, live)
            # 3D tools, camera warnings and animation drift all change the readback.
            a = images["seek-"+label][:h]
            b = images[label][:h]
            if live["regions"]:
                # The runtime adds a one-pixel border and a text label. Compare
                # the interior of the clickable area as well as the surrounding scene.
                keep = np.ones(b.shape[:2], dtype=bool)
                for region in live["regions"]:
                    left, top, width, height = [round(v) for v in region["bounds"]]
                    assert region["id"] == "inspect-beacon" and width > 20 and height > 40
                    x0, x1 = max(0, left-2), min(b.shape[1], left+width+2)
                    y0, y1 = max(0, top-2), min(b.shape[0], top+height+2)
                    keep[y0:y1, x0:x1] = False
                    keep[max(0, top+25):max(0, top+height-5), max(0, left+6):max(0, left+width-6)] = True
                assert keep.mean() > .97 and np.any(a[~keep] != b[~keep]), (label, float(keep.mean()))
                changes.setdefault("regionUiPixels", {})[label] = int((~keep).sum())
                a, b = a[keep][:, None], b[keep][:, None]
            identical(a, b, "Preview and Play pixels differ at "+label)
        assert frames["normal"]["view"] == 3 and frames["mask"]["view"] == 4 and frames["depth"]["view"] == 5
        assert frames["no-bloom"]["post"]["bloomLevels"] == 0
        assert frames["no-lut"]["post"]["lutContribution"] == 0
        assert all(frames["no-lens"]["post"][k] == 0 for k in ("lensRain", "lensRipple", "lensRadius"))
        assert frames["no-light"]["layeredLight"] == 0
        compare("seek-signal", "no-light", 8)
        for label in ("normal","mask","depth","no-bloom","no-lut","no-lens"):
            compare("seek-signal", label, .05)
        identical(images["seek-signal"], images["restored"], "Workbench reset changed the sample")
        assert frames["after-stop"]["source"] == "preview" and frames["after-stop"]["seconds"] == 1
        for field in ("camera", "poses", "post", "lights", "view", "layeredLight"):
            assert frames["restored"][field] == frames["after-stop"][field], ("Stop changed", field)
        identical(images["restored"], images["after-stop"], "Stop changed the restored viewport")
        identical(images["restored"], images["screen-reset"], "Comparison controls leaked into the scene")
        identical(images["layers-rigid"], images["layers-rewind"], "Layer comparison drift")
        identical(images["restored"], images["seek-final"], "Seeking through timeline keys changed the endpoint")
        identical(images["restored"], images["layers-restored"], "Mesh or particles leaked into the scene")
        for label in ("layers-mesh", "layers-particles", "layers-combined"):
            compare("layers-rigid", label, .05)
        identical(images["screen-wipe"], images["screen-rewind"], "Rewinding changed the wipe")
        for kind in ("dissolve", "wipe", "black", "white", "chromatic"):
            fx = frames["screen-"+kind]["transition"]
            assert fx["kind"] == kind and abs(fx["progress"] - .5) < 1e-5 and fx["originSeconds"] == 1, fx
        assert frames["screen-wipe"]["transition"]["rule"] == "curtain.png"
        assert "transition" not in frames["screen-bypass"] and "transition" not in frames["screen-after"]
        source, incoming, cross, wipe, dark, flash, fringe = [
            images["screen-"+label] for label in ("before", "bypass", "dissolve", "wipe", "black", "white", "chromatic")]
        third = source.shape[1]//3
        mae = lambda a, b: float(np.abs(a-b).mean())
        changes["screen"] = dict(before=mae(source, cross), incoming=mae(incoming, cross),
                                 wipeLeft=mae(wipe[:, :third], incoming[:, :third]),
                                 wipeRight=mae(wipe[:, -third:], source[:, -third:]),
                                 black=float(dark.mean(dtype=np.float64)), white=float(flash.mean(dtype=np.float64)), fringe=mae(cross, fringe))
        assert min(mae(source, cross), mae(incoming, cross)) > 1, changes
        # Amount 0.85 retains a small dissolve at both edges of the wipe.
        assert mae(wipe[:, :third], incoming[:, :third]) < .5*mae(cross[:, :third], incoming[:, :third]), changes
        assert mae(wipe[:, -third:], source[:, -third:]) < .5*mae(cross[:, -third:], source[:, -third:]), changes
        assert dark.mean() < .65*cross.mean() and flash.mean() > cross.mean()+60 and mae(cross, fringe) > 1, changes
    return dict(scene=measure_scene(images, frames), comparisons=changes)


def gpu_passes(output):
    timing = read(output/"timing.json")
    required = ("layered-2d-lighting", "layered-2d-composite", "lens-weather", "lens-defocus",
                *(f"bloom-level-{i}" for i in range(4)), "post-process-grade", "post-process-hud")
    passes = {p["name"]: p for p in timing["gpuPassTimings"]}
    assert all(name in passes and passes[name]["samples"] > 0 for name in required), list(passes)
    orders = {"weatherFirst": 0, "defocusFirst": 0}
    blends = particle_frames = 0
    with (output/"timing.passes.jsonl").open(encoding="utf-8") as traces:
        for line in traces:
            names = [p["name"] for p in json.loads(line)["passes"] if p["available"]]
            if "layered-2d-particles" in names:
                assert names.index("layered-2d-particles") < names.index("layered-2d-lighting")
                particle_frames += 1
            if "layered-2d-transition" in names:
                mix = names.index("layered-2d-transition")
                assert names.index("layered-2d-previous") < mix and names.index("layered-2d-lighting") < mix
                assert "layered-2d-composite" not in names
                blends += 1
                names[mix] = "layered-2d-composite"
            if not all(name in names for name in required):
                continue
            light, composite, weather, blur, *bloom, grade, display = map(names.index, required)
            assert light < composite < min(weather, blur) < max(weather, blur) < bloom[0], names
            assert bloom == sorted(bloom) and bloom[-1] < grade < display, names
            orders["weatherFirst" if weather < blur else "defocusFirst"] += 1
    assert all(orders.values()) and blends > 0 and particle_frames > 0, (orders, blends, particle_frames)
    return dict(device=timing["gpu"], orderSamples=orders, transitionSamples=blends, particleFrames=particle_frames,
                passes=[passes[name] for name in (*required, "layered-2d-particles", "layered-2d-previous", "layered-2d-transition")])


def run(executable, output, editor):
    link = build_contract(executable, editor)
    runtime, frames, clicks = capture(executable, output, editor, link["configuration"])
    write(output/"link.json", link)
    for label, state in frames.items():
        state["sha256"] = sha(output/"captures"/(label+".png"))
    write(output/"samples.json", frames)
    changes = inspect(output, editor, runtime, frames)
    summary = dict(host=executable.name, configuration=link["configuration"], executableSha256=sha(executable), frames=len(frames),
                   input=clicks, visualDifferences=changes, validationSteps=read(output/"validation.json")["completedSteps"],
                   editorActions=len(runtime.get("editorActions",[])), audioStarts=runtime["audioStarts"], sourceUnchanged=True, liveBuffers=0, liveImages=0,
                   gpu=gpu_passes(output))
    write(output/"summary.json", summary)
    print(json.dumps(summary))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", required=True, type=Path)
    parser.add_argument("--editor", action="store_true")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.output:
        run(args.executable.resolve(), args.output.resolve(), args.editor)
    else:
        with tempfile.TemporaryDirectory(prefix="azure-story-") as folder:
            run(args.executable.resolve(), Path(folder), args.editor)
