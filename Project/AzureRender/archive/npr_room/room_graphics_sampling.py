"""Opt-in scene sampling requests for the detached Room graphics preview."""

import argparse
from copy import deepcopy
import ctypes
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import time
import uuid

from .room_graphics_options import DESKTOP_TIER, assemble_preview
from .room_graphics_probe import ENGINE, sha
from .room_graphics_store import snapshot
from .room_parity_audit import checked, load, require
from .room_ui_project import replace_once


WINDOW = "room-display-window"
PRESENTATION = "azure.window-presentation"
SAMPLING = "azure.scene-sampling"

# Only these reviewed startup programs share the transition-only init branch.
# Pin the surrounding control flow as well as the insertion point: moving
# publication to the commit step can invalidate an already prepared renderer.
STARTUP_PROGRAMS = {
    "eb798858bb797dc011f4cd811a4e05cc92a654225c79778f2b05a89828c694cf",  # example
    "b7b64d1e9ecc94776323bdf5fd01c147fdbe9f7458991f6b88fa74f8a426c157",  # localized
}

TRANSITION_SCALE = """local function validOption(number, minimum, maximum)
    return type(number) == "number" and number >= minimum and number <= maximum and number % 1 == 0
end

local function publishRoomScale()
    local data = self:read_save("room-graphics-options")
    if type(data) == "table" and #data == 3 and data[1] == 1
        and validOption(data[2], 0, 2) and validOption(data[3], 35, 100) then
        self:set("azure.scene-sampling", "scalePercent", math.floor(data[3]))
    end
end

"""

# The host owns explicit configuration precedence and target allocation.
# Only run this preview against a host that registers azure.scene-sampling.
PUBLISH = """
local function publishSavedScale()
    local sampling = "azure.scene-sampling"
    if window:has(sampling) and window:get(sampling, "scalePercent") ~= percent then
        window:set(sampling, "scalePercent", percent)
    end
end

"""


def attach_sampling(level):
    """Return a detached level with exactly one sampling request source."""
    result = deepcopy(level)
    nodes = result.get("nodes")
    if not isinstance(nodes, list) or not all(isinstance(n, dict) and isinstance(n.get("components", {}), dict)
                                               for n in nodes):
        raise ValueError("Expected level nodes")
    windows = [n for n in nodes if n.get("id") == WINDOW]
    if len(windows) != 1:
        raise ValueError("Expected one display window")
    components = windows[0].get("components", {})
    window = components.get(PRESENTATION)
    if not isinstance(window, dict) or window.get("type") != PRESENTATION or window.get("version") != 1:
        raise ValueError("Expected window presentation v1")
    if any(SAMPLING in n.get("components", {}) for n in nodes):
        raise ValueError("Existing scene sampling request")
    components[SAMPLING] = {"type": SAMPLING, "version": 1, "data": {"scalePercent": 100}}
    return result


def sampling_controller(program):
    marker = "local function loadOptions()"
    program = replace_once(program, marker, PUBLISH + marker)
    loaded = "        quality, percent = math.floor(data[2]), math.floor(data[3])"
    program = replace_once(program, loaded, loaded + "\n        publishSavedScale()")
    committed = "        if persist(graphicsSlot, {1, selected, scale}) then\n            quality, percent = selected, scale"
    return replace_once(program, committed, committed + "\n            publishSavedScale()")


def assemble_sampling_preview(project, level, document, controller, *, initial_tier=DESKTOP_TIER):
    candidate, markup, program = assemble_preview(project, document, controller, initial_tier=initial_tier)
    return candidate, attach_sampling(level), markup, sampling_controller(program)


def assemble_transition_sampling(level, program):
    """Return a detached transition and shared startup script for a sampling-aware Room."""
    require(isinstance(level, dict) and type(level.get("schemaVersion")) is int
            and level["schemaVersion"] == 1 and level.get("id") == "transition"
            and level.get("sceneType") == "sample", "Expected the transition level")
    nodes = level.get("nodes")
    require(isinstance(nodes, list) and len(nodes) == 1 and isinstance(nodes[0], dict)
            and nodes[0].get("id") == "transition", "Expected one transition node")
    components = nodes[0].get("components")
    require(isinstance(components, dict) and set(components) == {"azure.script", "azure.game-ui"},
            "Expected an unmodified transition controller and UI")
    for kind, asset in (("azure.script", "startup-flow.lua"), ("azure.game-ui", "startup-flow.rml")):
        item = components[kind]
        require(isinstance(item, dict) and item.get("type") == kind
                and type(item.get("version")) is int and item["version"] == 1,
                f"Expected {kind} v1")
        data = item.get("data")
        require(isinstance(data, dict) and data.get("asset") == "assets:/" + asset
                and data.get("enabled", True) is True, f"Expected enabled {asset}")
    require(isinstance(program, str), "Expected startup Lua text")
    source = program.replace("\r\n", "\n")
    require(hashlib.sha256(source.encode("utf8")).hexdigest() in STARTUP_PROGRAMS,
            "Unrecognized or already instrumented startup program")
    branch = 'function init()\n    if self.id == "transition" then\n'
    patched = replace_once(source, branch, TRANSITION_SCALE + branch + "        publishRoomScale()\n")
    result = deepcopy(level)
    result["nodes"][0]["components"][SAMPLING] = {
        "type": SAMPLING, "version": 1, "data": {"scalePercent": 100}}
    return result, patched


def save_json(path, value):
    with path.open("x", encoding="utf8") as stream:
        json.dump(value, stream, ensure_ascii=False, separators=(",", ":"))


def initialize_panel_before_input(controller):
    # ScriptBindingHost defers init UI effects until the next beginFrame.
    # Keep this one-time reset ordered before the first synchronous toggle.
    reset = '    self:ui_visible("display-panel", false)'
    controller = replace_once(controller, "function init()", "local resetPanel\nfunction init()")
    controller = replace_once(controller, reset, "    resetPanel = true")
    first = "function update()\n    local value = current()"
    return replace_once(controller, first, """function update()
    if resetPanel then
        self:ui_visible("display-panel", false)
        resetPanel = false
    end
    local value = current()""")


def assemble_player_fixture(stage, source, project_dir, installation, token):
    """Reuse the inspector's scene and systems, plus only Room's display controller."""
    for name, digest in stage["inputs"].items():
        checked(source / name, digest)
        dest = project_dir / name
        dest.parent.mkdir(exist_ok=True, parents=True)
        require(not dest.exists() and dest.resolve().is_relative_to(project_dir), "Fixture path collision")
        shutil.copyfile(source / name, dest)
        checked(dest, digest)
    receipt = installation / "rollback/approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    index = installation / "installation.json"
    checked(index, load(receipt)["installationSHA256"])
    info = load(index)
    root = Path(info["root"])
    room = root / "session" / ("room-" + info["project"])

    def original(name):
        path = room / name
        checked(path, info["files"][path.relative_to(root).as_posix()])
        return path

    preview, scene, markup, controller = assemble_sampling_preview(
        load(original("project.azureproject")), load(original("assets/room.azurelevel")),
        original("assets/timer.rml").read_text(encoding="utf8"), original("assets/display.lua").read_text(encoding="utf8"))
    assets = project_dir / "assets"
    refs = {}
    for name in sorted(set(re.findall(r"[\w.-]+\.(?:png|ttf|otf)", markup))):
        path = original("assets/" + name)
        ref = Path(os.path.relpath(path, assets)).as_posix()
        require(len(str(assets / ref)) < 260, "UI reference exceeds Windows path limit")
        refs[name] = sha(path)
        markup = re.sub(r"(?<![\w./-])" + re.escape(name), lambda _: ref, markup)
    require(len(refs) == 11, "Unexpected UI dependencies")
    (assets / "timer.rml").write_text(markup, encoding="utf8")
    (assets / "display.lua").write_text(initialize_panel_before_input(controller), encoding="utf8")
    entry = project_dir / "project.azureproject"
    project = load(entry)
    project["id"] = token
    inputs = project["runtime"]["input"]
    require(not inputs.keys() & preview["runtime"]["input"].keys(), "Action collision")
    inputs.update(preview["runtime"]["input"])
    for key, name in enumerate(("display-toggle", "settings-quality-high", "settings-quality-medium"), 290):
        require(not inputs[name] and not any(key in keys for keys in inputs.values()), "Replay key collision")
        inputs[name] = [key]
    level = assets / "inspection.azurelevel"
    inspection = load(level)
    for name in (WINDOW, "room-display", "room-timer"):
        item = next(n for n in scene["nodes"] if n["id"] == name)
        if name == "room-timer":
            item["components"].pop("azure.script")
        inspection["nodes"].append(item)
    entry.write_text(json.dumps(project), encoding="utf8")
    level.write_text(json.dumps(inspection), encoding="utf8")
    return refs


def trace_dimensions(raw, output, scene, frames):
    """Keep Vulkan attachment, viewport and capture extents without storing the full API stream."""
    trace, lines, keep = [], [], False
    for line in raw.splitlines():
        if line.startswith((b"[", b"Allocator", b"Capture", b"Rendered", b"Error", b"Failed")):
            lines.append(line)
        if line.startswith(b"vk") and b"(" in line:
            name = line.partition(b"(")[0]
            keep = name in (b"vkCreateImage", b"vkCreateFramebuffer", b"vkCmdBeginRenderPass",
                            b"vkCmdSetViewport", b"vkCmdCopyImageToBuffer")
        if keep:
            trace.append(line)
    blob = b"\n".join(trace)
    (output / "vk.gz").write_bytes(gzip.compress(blob))
    (output / "run.log").write_bytes(b"\n".join(lines))
    dims = {}
    for call in re.split(rb"(?m)^vk", blob)[1:]:
        key = call.partition(b"(")[0].decode("ascii")
        size = [int(x) for x in re.findall(rb"(?:width|height):\s+\S+ = (\d+)", call)[:2]]
        dims.setdefault(key, []).append(size)
    save_json(output / "dimensions.json", dims)
    for key in ("CreateImage", "CreateFramebuffer", "CmdBeginRenderPass", "CmdSetViewport"):
        require(scene in dims.get(key, []), "Missing GPU extent: " + key)
    require(dims.get("CmdCopyImageToBuffer") == [[1280, 720]] * frames, "Incorrect output copies")
    return {key: rows.count(scene) for key, rows in dims.items()}


def thumb_center(image, percent, visible):
    from PIL import Image
    with Image.open(image) as frame:
        rgb = frame.convert("RGB")
        hits = [x for x in range(586, 802) if rgb.getpixel((x, 284))[1] - rgb.getpixel((x, 284))[0] > 40]
        if not visible:
            require(not hits, "Unexpected slider at startup")
            return None
        cx = (hits[0] + hits[-1]) / 2 if hits else None
        require(15 <= len(hits) <= 19 and abs(cx - (595 + (percent - 35) * 199 / 65)) <= 2,
                "Slider missing or misplaced")
        return cx


def launch_case(exe, resources, runtime, build, project, profile, output, selected, percent, timeout, start_frame):
    output.mkdir()
    frames = 17 if selected else 7
    actions = [{"frame": frame, "action": "key", "key": key, "down": frame % 2 == 1}
               for frame, key in enumerate((290, 290, selected, selected), start_frame)] if selected else []
    save_json(output / "actions.json", dict(schemaVersion=1, actions=actions))
    args = list(map(str, [exe, "--project", project / "project.azureproject", "--resource-root", resources,
                          "--save-root", profile, "--width", 1280, "--height", 720, "--headless",
                          "--fixed-frame-step", "--capture-fps", 60, "--hud", "--game-actions", output / "actions.json",
                          "--runtime-report", output / "runtime.json", "--capture-dir", output / "frames",
                          "--capture-frames", frames, "--gpu-pass-timing", "--gpu-timing-output", output / "timing.json"]))
    sdk = Path(os.environ["VULKAN_SDK"]) / "Bin"
    env = dict(os.environ, PATH=f"{runtime};{build};" + os.environ["PATH"], TMP=str(output), TEMP=str(output),
               VK_LAYER_PATH=str(sdk), VK_INSTANCE_LAYERS="VK_LAYER_LUNARG_api_dump",
               VK_LOADER_DRIVERS_SELECT="*nv-vk64*", VK_APIDUMP_OUTPUT_FORMAT="text", VK_APIDUMP_DETAILED="true",
               VK_APIDUMP_FLUSH="true", AZURERENDER_RESOURCE_ROOT=str(runtime), AZURERENDER_REUSE_LEVEL_COMPONENTS="1")
    require(not env.get("AZURERENDER_RECORDING_MODE") and timeout > 2, "Unexpected launch environment")
    save_json(output / "command.json", dict(args=args, exe=sha(exe), layer=sha(sdk / "VkLayer_api_dump.dll")))
    proc = subprocess.run(args, cwd=output, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          timeout=min(36, timeout))
    raw = proc.stdout
    scene = [1280 * percent // 100, 720 * percent // 100]
    counts = trace_dimensions(raw, output, scene, frames)
    require(proc.returncode == 0 and b"Allocator after unload: buffers=0 images=0" in raw, "Player unload failed")
    require(not any(error in raw for error in (b"Validation Error", b"VUID-", b"[warning][game-ui]", b"[error]")),
            "Validation or UI diagnostics")
    state = load(output / "runtime.json")
    require(not state["scriptErrors"] and not state["presentationErrors"] and state["activeScripts"] == 3
            and state["replayedActions"] == len(actions) and state["replayDelayedFrames"] == 0 and state["uiDrawCalls"] > 0,
            "Missing runtime actions or UI")
    capture = output / "frames/capture_manifest.json"
    data = load(capture)
    require([data["sceneRenderWidth"], data["sceneRenderHeight"]] == scene and data["hudEnabled"]
            and [data["width"], data["height"]] == [1280, 720]
            and data["sceneDisplayMaskBytes"] == scene[0] * scene[1] * 2
            and data["capturedFrames"] == data["renderedFrames"] == frames, "Capture extent mismatch")
    images = sorted((output / "frames").glob("frame_*.png"))
    require(len(images) == frames, "Incomplete capture")
    from PIL import Image
    for image in images:
        with Image.open(image) as frame:
            frame.load()
            require(frame.size == (1280, 720), "Wrong output size")
    # Match the cyan thumb on the 7838 GameUi track during and after the opening animation.
    seventh = thumb_center(images[6], percent, bool(selected))
    cx = thumb_center(images[-1], percent, bool(selected))
    if not selected:
        for image in images[:-1]:
            thumb_center(image, percent, False)
    return dict(exitCode=proc.returncode, scene=scene, output=[1280, 720], mask=data["sceneDisplayMaskBytes"],
                thumbCenterX=cx, seventhFrameX=seventh, thumbScanY=284,
                gpu=data["gpu"], uiDrawCalls=state["uiDrawCalls"], replayed=state["replayedActions"],
                vkSceneCounts=counts, hud=data["hudEnabled"], samples=data["rasterizationSamples"],
                lastFrame=sha(images[-1]), capture=sha(capture), runtime=sha(output / "runtime.json"))


def player_checks(installation, host, run, binding, scales, first_step=False):
    start = time.monotonic()
    require(run.resolve() == run and run.parent == ENGINE / "build/runs" and "-room-c47-" in run.name
            and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED, "Expected managed compressed run")
    budget = load(run / "budget.json")
    require(budget["allowed"] and 0 < budget["plannedBytes"] <= 36 * 1024**2, "Unapproved budget")
    checked(binding, "5a948e6c52430d4d80487711ebdc252f13fdc64226e074d8aa59cdad289b904a")
    checked(host / "handoff.json", "3cccc15b9a2e9c4c45494d5f624a457c8a651af2df3373928b78d747129d3da9")
    checked(host / "stage.json", "ffe4a04071ea81831d77bd24b390d45045e5243933cde5807d27c6743dc4a08f")
    stage = load(host / "stage.json")
    exe = host / "bin/AzurePlayer.exe"
    checked(exe, load(binding)["host"]["player"])
    resources = run.parent / "20261214-221013-ar11-a7293d/res"
    runtime = run.parent / "20261214-185712-performance-b21-scene-ef5e86/trial/bin"
    build = ENGINE / "build/ninja-msvc-release"
    shader_list = run.parent / "20261215-090453-core34-visual-c7e864/public-shaders.json"
    checked(shader_list, stage["shaderHash"])
    require({p.name: sha(p) for p in (resources / "shaders").glob("*.spv")} == load(shader_list),
            "Shader set mismatch")
    for name, digest in stage["assets"].items():
        checked(host / "bin" / name, digest)
    for name in ("rmlui.dll", "lua.dll"):
        checked((runtime if (runtime / name).exists() else build) / name, load(binding)["inputs"][name])
    rows = load(binding)["processes"]
    token = "c47-" + uuid.uuid4().hex
    project = run / ("p" + token[4:7])
    project.mkdir()
    refs = assemble_player_fixture(stage, host / "public", project, installation, token)
    pinned = {p.relative_to(project): sha(p) for p in project.rglob("*") if p.is_file()}
    report = dict(project=token, exe=sha(exe), sourceDispatch=7880, externalFiles=refs,
                  inputs={str(p): digest for p, digest in pinned.items()}, pointerReplay=False, cases=[])
    for percent in scales:
        # Seed from recorded native drags. The player then commits the other quality
        # through a normal project action and reads that exact file on restart.
        folder = run / (project.name + "-" + str(percent))
        directory = folder / "save" / ("project-" + token.encode().hex())
        directory.mkdir(parents=True)
        target = directory / "save-room-graphics-options.json"
        if percent in (75, 50):
            original = rows[0 if percent == 75 else -1]["snapshot"]
            seed = original["data"]
        else:
            seed = dict(schemaVersion=1, payload=next(d["after"] for d in rows[0]["drags"] if d["after"][2] == percent))
        save_json(target, seed)
        if percent in (75, 50):
            checked(target, original["sha256"])
        selected = 291 if seed["payload"][1] == 1 else 292
        expected = [1, 2 if selected == 291 else 1, percent]
        pair = dict(percent=percent, seed=snapshot(target))
        for phase in ("save", "reopen"):
            power = ctypes.create_string_buffer(12)
            require(ctypes.windll.kernel32.GetSystemPowerStatus(power) and power.raw[0] == 1, "AC required")
            require(shutil.disk_usage(run).free >= 60 * 1024**3 + 6 * 1024**2, "Disk reserve reached")
            require(sum(f.stat().st_size for f in run.rglob("*") if f.is_file()) < 30 * 1024**2, "Run budget")
            key = None if first_step and phase == "reopen" else selected
            result = launch_case(exe, resources, runtime, build, project, folder / "save", folder / ("run-" + phase),
                                 key, percent, 116 - (time.monotonic() - start), 1 if first_step else 3)
            result["snapshot"] = snapshot(target)
            require(result["snapshot"]["data"] == dict(schemaVersion=1, payload=expected), "Action save mismatch")
            if phase == "reopen":
                require(result["snapshot"] == pair["save"]["snapshot"], "Redundant save on restart")
            for path, digest in pinned.items():
                checked(project / path, digest)
            pair[phase] = result
            save_json(folder / (phase + ".json"), result)
        report["cases"].append(pair)
    report["passed"] = True
    save_json(run / (project.name + ".json"), report)
    print(run / (project.name + ".json"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("installation", "host", "run", "binding"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--scales", type=int, nargs="+", choices=(35, 50, 75, 100), required=True)
    parser.add_argument("--first-step", action="store_true", help="Toggle on step one and reopen without keys")
    args = parser.parse_args()
    player_checks(args.installation.resolve(), args.host.resolve(), args.run.absolute(),
                  args.binding.resolve(), args.scales, args.first_step)
