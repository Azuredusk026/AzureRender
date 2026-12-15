"""Measure Room's detached graphics page on the pinned player."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes
import os
from pathlib import Path
import shutil
import stat
import subprocess
import time
import uuid

from .launch_room_bundle import linked_media, resolve_grouped
from .room_graphics_probe import ENGINE, sha
from .room_graphics_sampling import assemble_sampling_preview, initialize_panel_before_input, save_json, thumb_center
from .room_graphics_store import snapshot
from .room_parity_audit import checked, load, pipelines, require


MIB = 1024**2
PROJECT = "e96762066d93bd6a59b93333fa7c17c7d8e1d20d5c30c757547f8626392f9dc8"
PLAYER = "edaacdac1ea841e2842131a3472419727ed21d1eb878f5595557bacaa12ffae6"
LEVEL = "assets/room.azurelevel"
ENTRY = "project.azureproject"
UI = "assets/timer.rml"
SCRIPT = "assets/display.lua"
FRAMES = 9


def media_source(relative, digest, row, roots):
    """Only immutable media explicitly approved for linking can share storage."""
    name = "room/" + relative
    if not row or row["mode"] != "link" or row["sha256"] != digest or not linked_media(Path(name)):
        return None
    require(row["target"] == name, "Media target mismatch")
    root = roots[row["root"]]
    source = root / row["source"]
    require(source.is_relative_to(root) and ".." not in source.parts, "Redirected media")
    return source


def verify_files(entries):
    paths = list(entries)
    require(resolve_grouped(paths) == paths, "Redirected input")
    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(checked, paths, entries.values()))


def preview(project, level, markup, script, token):
    settings = level["renderSettings"]
    require(project["materialStencil"] is True and project["startupScene"] == "assets:/boot.azurelevel"
            and settings["renderer"] == "sample" and settings["antiAliasing"] == 1
            and len(level["nodes"]) == 616 and sum("azure.script" in n.get("components", {}) for n in level["nodes"]) == 8,
            "Unexpected Room configuration")
    detached, scene, document, controller = assemble_sampling_preview(project, level, markup, script)
    detached.update(id=token, startupScene="assets:/room.azurelevel")
    inputs = detached["runtime"]["input"]
    for key, name in enumerate(("display-toggle", "settings-quality-high"), 290):
        require(not inputs[name] and not any(key in keys for keys in inputs.values()), "Replay key collision")
        inputs[name] = [key]
    require(scene["renderSettings"] == settings and detached["materialStencil"], "Rendering policy changed")
    return {ENTRY: detached, LEVEL: scene, UI: document, SCRIPT: initialize_panel_before_input(controller)}


def approved(installation):
    receipt = installation / "rollback/approval-6850.json"
    checked(receipt, "1246c40990bc5db6647500b285f6009c0a3d5c54a9c06581aa43398dfda462a4")
    index = installation / "installation.json"
    checked(index, load(receipt)["installationSHA256"])
    info = load(index)
    root = Path(info["root"])
    require(info["project"] == PROJECT and root.resolve(strict=True) == root, "Unexpected 6850 source")
    lock = root / "room-private-lock.json"
    checked(lock, info["files"][lock.name])
    return root, info["files"], load(lock)


def materialize(root, files, lock, project, token):
    prefix = f"session/room-{PROJECT}/"
    base = root / prefix
    checked(base / ".project-lock.json", PROJECT)
    rows = {f["target"]: f for f in lock["files"]}
    roots = {k: Path(v) for k, v in lock["roots"].items()}
    sources, links = {}, {}
    for name, digest in files.items():
        if not name.startswith(prefix) or name == prefix + ".project-lock.json":
            continue
        rel = name[len(prefix):]
        path = base / rel
        require((rel == ENTRY or rel.startswith("assets/")) and ".." not in path.parts
                and path.is_relative_to(base), "Unexpected source path")
        sources[rel] = path
        donor = media_source(rel, digest, rows.get("room/" + rel), roots)
        if donor:
            links[rel] = donor
    for group in (sources, links):
        verify_files({path: files[prefix + rel] for rel, path in group.items()})
    shared = sum(path.stat().st_size for path in links.values())
    private = sum(path.stat().st_size for rel, path in sources.items() if rel not in links)
    # The installation includes the signed project lock, which is verified but never installed in a modified project.
    require((len(sources), len(links), private, shared) == (3412, 1366, 75893082, 774917535),
            f"Unexpected copy budget: {len(sources)} {len(links)} {private} {shared}")
    edits = preview(load(sources[ENTRY]), load(sources[LEVEL]), sources[UI].read_text(encoding="utf8"),
                    sources[SCRIPT].read_text(encoding="utf8"), token)
    require(links.keys().isdisjoint(edits), "Mutable file selected for sharing")
    project.mkdir()
    def install(rel):
        path = sources[rel]
        target = project / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        if rel in links:
            os.link(links[rel], target)
        elif rel in edits and isinstance(edits[rel], str):
            with target.open("x", encoding="utf8", newline="\n") as stream:
                stream.write(edits[rel])
        elif rel in edits:
            save_json(target, edits[rel])
        elif path.suffix == ".azmeta":
            metadata = load(path)
            metadata.setdefault("settings", {})["retainSourceSnapshot"] = False
            save_json(target, metadata)
        else:
            with target.open("xb") as dest, path.open("rb") as src:
                shutil.copyfileobj(src, dest)
        digest = sha(target)
        if rel not in edits and path.suffix != ".azmeta":
            require(digest == files[prefix + rel], "Copy mismatch: " + rel)
        return rel, digest

    with ThreadPoolExecutor(max_workers=4) as pool:
        pinned = dict(pool.map(install, sources))
    save_json(project.parent / "inputs.json", pinned)
    return pinned, dict(privateSourceBytes=private, linkedBytes=shared, mediaCount=len(links), files=len(pinned),
                        inputs=sha(project.parent / "inputs.json"), overrides=sorted(edits), retainSourceSnapshot=False,
                        entities=len(edits[LEVEL]["nodes"]), renderSettings=edits[LEVEL]["renderSettings"])


def verify_host(host, binding, root, files):
    checked(binding, "5a948e6c52430d4d80487711ebdc252f13fdc64226e074d8aa59cdad289b904a")
    checked(host / "handoff.json", "3cccc15b9a2e9c4c45494d5f624a457c8a651af2df3373928b78d747129d3da9")
    checked(host / "stage.json", "ffe4a04071ea81831d77bd24b390d45045e5243933cde5807d27c6743dc4a08f")
    checked(host / "compile.json", "4e084b4c4378d791df0ba3caa7dcdc749dd06d2a057acc4163cfc7871378f3fe")
    source_hashes = load(host / "compile.json")["sources"]
    for name in ("src/render/SceneMultisampling.cpp", "src/app/AzureRenderApp.cpp", "src/app/AzureRenderApp.hpp",
                 "src/scenes/SampleSceneRenderer.cpp", "src/app/AzureRenderCapture.cpp"):
        checked(host / "candidate" / name, source_hashes[name])
    exe = host / "bin/AzurePlayer.exe"
    checked(exe, PLAYER)
    stage = load(host / "stage.json")
    require(stage["candidate"] == PLAYER == load(binding)["host"]["player"], "Unexpected host")
    resources = host.parent / "20261214-221013-ar11-a7293d/res"
    shader_list = host.parent / "20261215-090453-core34-visual-c7e864/public-shaders.json"
    checked(shader_list, stage["shaderHash"])
    shaders = load(shader_list)
    require({p.name: sha(p) for p in (resources / "shaders").glob("*.spv")} == shaders, "Shader mismatch")
    for name, digest in stage["assets"].items():
        checked(host / "bin" / name, digest)
    runtime = root / "session/runtime/bin"
    dlls = {Path(k).name.lower(): v for k, v in files.items()
            if k.startswith("session/runtime/bin/") and k.lower().endswith(".dll")}
    require(dlls and {p.name.lower(): sha(p) for p in runtime.glob("*.dll")} == dlls
            and not list(exe.parent.glob("*.dll")), "Unexpected runtime libraries")
    for name in ("rmlui.dll", "lua.dll"):
        require(dlls[name] == load(binding)["inputs"][name], "Host dependency mismatch")
    return exe, resources, runtime, dict(player=PLAYER, shaders=stage["shaderHash"], count=len(shaders),
                                         dlls=dlls, contract=load(host / "handoff.json")["contract"])


def quality_evidence(profiles, quality, data):
    require(type(quality) is int and quality in range(3), "Unknown preset")
    name = ("Performant", "Balanced", "HighFidelity")[quality]
    values = profiles[name]["settings"]
    require(data["antiAliasing"] == 1 and data["antiAliasingPipeline"] == "linear-display-spatial-v1"
            and data["rasterizationSamples"] == 1 and data["multisampleRequested"] is False
            and not data["multisampleFallback"], "Authored single-sample policy changed")
    return dict(savedPreset=name, originalTargetSamples=values["MSAA"],
                originalMainShadow=values["MainLightShadowmapResolution"] if values["MainLightShadowsSupported"] else 0,
                originalCascades=values["ShadowCascadeCount"], presetForwardedToRenderer=False,
                hostRequestedMSAA=data["multisampleRequested"], actualSamples=data["rasterizationSamples"],
                fallback=data["multisampleFallback"], shadowMapConstant=4096, effectiveMainShadow=None,
                upscalerContract=data["antiAliasingPipeline"], fsr=False)


def measure(folder, profile, project, exe, resources, runtime, deadline):
    actions = [dict(frame=f, action="key", key=key, down=bool(f % 2))
               for f, key in enumerate((290, 290, 291, 291), 1)]
    save_json(folder / "actions.json", dict(schemaVersion=1, actions=actions))
    args = list(map(str, [exe, "--project", project / ENTRY, "--resource-root", resources,
                          "--save-root", profile, "--width", 1280, "--height", 720, "--headless",
                          "--fixed-frame-step", "--capture-fps", 60, "--hud", "--game-actions", folder / "actions.json",
                          "--runtime-report", folder / "runtime.json", "--capture-dir", folder / "frames",
                          "--capture-frames", FRAMES, "--gpu-pass-timing", "--gpu-timing-output", folder / "timing.json"]))
    env = {k: v for k, v in os.environ.items() if not k.startswith(("AZURERENDER_", "VK_"))}
    system = os.environ["SystemRoot"]
    env.update(PATH=f"{runtime};{system}\\System32;{system}", TMP=str(folder), TEMP=str(folder),
               VK_LOADER_DRIVERS_SELECT="*nv-vk64*", AZURERENDER_RESOURCE_ROOT=str(runtime),
               AZURERENDER_REUSE_LEVEL_COMPONENTS="1")
    save_json(folder / "command.json", args)
    power = ctypes.create_string_buffer(12)
    require(ctypes.windll.kernel32.GetSystemPowerStatus(power) and power.raw[0] == 1, "AC required")
    require(deadline - time.monotonic() >= 40, "Insufficient dispatch time")
    proc = subprocess.run(args, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          timeout=deadline - time.monotonic())
    raw = proc.stdout
    (folder / "player.log").write_bytes(raw)
    require(proc.returncode == 0 and b"Allocator after unload: buffers=0 images=0" in raw, "Player unload failed")
    require(not any(error in raw for error in (b"Validation Error", b"VUID-", b"[warning][game-ui]", b"[error]")),
            "Player diagnostics")
    state = load(folder / "runtime.json")
    require(not state["scriptErrors"] and not state["presentationErrors"] and state["activeScripts"] == 8
            and state["replayedActions"] == len(actions) and not state["replayDelayedFrames"] and state["uiDrawCalls"],
            "Room action or UI failure")
    capture = folder / "frames/capture_manifest.json"
    data = load(capture)
    require([data["sceneRenderWidth"], data["sceneRenderHeight"]] == [640, 360] and data["hudEnabled"]
            and [data["width"], data["height"]] == [1280, 720] and data["sceneDisplayMaskBytes"] == 640 * 360 * 2
            and data["capturedFrames"] == data["renderedFrames"] == FRAMES, "Unexpected Room extent")
    images = sorted((folder / "frames").glob("frame_*.png"))
    require(len(images) == FRAMES, "Incomplete frame set")
    from PIL import Image
    for image in images:
        with Image.open(image) as frame:
            frame.load()
            require(frame.size == (1280, 720), "Unexpected frame size")
    return data, dict(scene=[640, 360], output=[1280, 720], gpu=data["gpu"], frames=FRAMES,
                      thumbX=[thumb_center(p, 50, True) for p in (images[6], images[-1])],
                      scripts=state["activeScripts"], actions=state["replayedActions"], hud=state["uiDrawCalls"],
                      capture=sha(capture), last=sha(images[-1]), runtime=sha(folder / "runtime.json"),
                      log=sha(folder / "player.log"), exitCode=proc.returncode, unloaded=True)


def run_live(installation, host, binding, recovery, run, resume=None):
    deadline = time.monotonic() + 118
    require(run.resolve() == run and run.parent == ENGINE / "build/runs" and "-room-c48-" in run.name
            and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED, "Expected isolated compressed run")
    budget = load(run / "budget.json")
    require(budget["allowed"] and 120 * MIB <= budget["plannedBytes"] <= 127 * MIB and
            shutil.disk_usage(run).free > 60 * 1024**3 + budget["plannedBytes"], "Budget or disk reserve")
    root, files, lock = approved(installation)
    exe, resources, runtime, verified = verify_host(host, binding, root, files)
    reference = pipelines(recovery)
    folder = run / "room"
    project = folder / "p"
    if resume:
        require(folder.resolve(strict=True) == folder and not (folder / "command.json").exists(),
                "Only a pre-launch interruption can be resumed")
        checked(folder / "prepared.json", resume)
        previous = load(folder / "prepared.json")
        preparation, token = previous["preparation"], previous["project"]
        require(token == "c48-" + uuid.UUID(token[4:]).hex, "Unexpected test project")
        checked(folder / "inputs.json", preparation["inputs"])
        pinned = load(folder / "inputs.json")
        verify_files({project / rel: digest for rel, digest in pinned.items()})
    else:
        folder.mkdir()
        token = "c48-" + uuid.uuid4().hex
        pinned, preparation = materialize(root, files, lock, project, token)
    profile = folder / "save"
    target = profile / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
    seed = load(binding)["processes"][-1]["snapshot"]
    require(seed["data"] == dict(schemaVersion=1, payload=[1, 1, 50]), "Expected 7880 medium 50%")
    if not resume:
        target.parent.mkdir(parents=True)
        save_json(target, seed["data"])
    checked(target, seed["sha256"])
    report = dict(project=token, lock=PROJECT, sourceDispatch=7880, host=verified, originalProfiles=reference,
                  preparation=preparation, before=snapshot(target), officialStartupMeasured=False)
    if resume:
        require(report == previous, "Prepared inputs changed")
        folder = folder / "resume"
        folder.mkdir()
    else:
        save_json(folder / "prepared.json", report)
    data, result = measure(folder, profile, project, exe, resources, runtime, deadline)
    after = snapshot(target)
    require(after["data"] == dict(schemaVersion=1, payload=[1, 2, 50]), "Expected high 50%")
    verify_files({project / rel: digest for rel, digest in pinned.items()})
    private = sum(p.stat().st_size for p in run.rglob("*") if p.is_file() and p.stat().st_nlink == 1)
    require(private + MIB <= budget["plannedBytes"], "Private byte budget exceeded")
    report.update(result=result, after=after, privateBytesBeforeReceipt=private,
                  quality=quality_evidence(reference, after["data"]["payload"][1], data))
    save_json(folder / "verified.json", report)
    print(folder / "verified.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("installation", "host", "binding", "recovery", "run"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--resume", help="SHA-256 of a prepared receipt interrupted before process creation")
    args = parser.parse_args()
    run_live(args.installation.resolve(), args.host.resolve(), args.binding.resolve(), args.recovery.resolve(),
             args.run.absolute(), args.resume)
