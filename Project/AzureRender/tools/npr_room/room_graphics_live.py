"""Measure Room's detached graphics page on the pinned player."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import ctypes
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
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
TRANSITION = "assets/transition.azurelevel"
STARTUP = "assets/startup-flow.lua"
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


def check_source_scene(project, level):
    settings = level["renderSettings"]
    require(project["materialStencil"] is True and project["startupScene"] == "assets:/boot.azurelevel"
            and settings["renderer"] == "sample" and settings["antiAliasing"] == 1
            and len(level["nodes"]) == 616 and sum("azure.script" in n.get("components", {}) for n in level["nodes"]) == 8,
            "Unexpected Room configuration")
    return settings


def interactive_preview(project, level, markup, script, transition, startup, token, *, initial_tier):
    """Keep all startup levels and authored inputs. Do not install the measurement shortcuts."""
    from .room_graphics_restart import label_restart
    from .room_graphics_sampling import assemble_transition_sampling
    settings = check_source_scene(project, level)
    require(type(token) is str and token and token != project.get("id"), "Expected a new project identity")
    detached, scene, document, controller = assemble_sampling_preview(
        project, level, markup, script, initial_tier=initial_tier)
    detached["id"] = token
    transition_scene, program = assemble_transition_sampling(transition, startup)
    require(scene["renderSettings"] == settings and detached["materialStencil"], "Rendering policy changed")
    return {ENTRY: detached, LEVEL: scene, UI: document,
            SCRIPT: initialize_panel_before_input(label_restart(controller)),
            TRANSITION: transition_scene, STARTUP: program}


def preview(project, level, markup, script, token):
    settings = check_source_scene(project, level)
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


def materialize(root, files, lock, project, token, *, matrix=False, interactive_tier=None, picture_source=None,
                picture_progression=False, desktop_layout=False, main_source=None, script_tables=False,
                phase_voice=False, environment_shop=False, rest_voice=False, extra_story=False, small_talk=False):
    require(type(desktop_layout) is bool and (not desktop_layout or interactive_tier is not None),
            "Desktop layout requires an interactive preview")
    require(not matrix or interactive_tier is None, "Cannot mix interactive mode and measurement shortcuts")
    require(type(picture_progression) is bool and (not picture_progression or picture_source is not None),
            "Story progression requires local picture inputs")
    require(picture_source is None or (interactive_tier is not None and isinstance(picture_source, Path)),
            "Picture story requires a private interactive preview")
    require(main_source is None or (interactive_tier is not None and isinstance(main_source, Path)
            and (picture_source is None or main_source == picture_source)), "Expected one local story edition")
    require(type(script_tables) is bool and (not script_tables or main_source is not None),
            "Script tables require the complete main route")
    require(type(phase_voice) is bool and (not phase_voice or script_tables),
            "Phase dialogue requires script tables")
    require(type(rest_voice) is bool and (not rest_voice or phase_voice),
            "Rest dialogue requires phase dialogue")
    require(type(small_talk) is bool and (not small_talk or rest_voice),
            "Small talk requires rest dialogue")
    require(type(environment_shop) is bool and (not environment_shop or main_source is not None),
            "Environment shop requires the local source for window unlocks")
    require(type(extra_story) is bool and (not extra_story or (environment_shop and script_tables)),
            "Extra episodes require script tables and the environment shop")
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
    source_data = (load(sources[ENTRY]), load(sources[LEVEL]), sources[UI].read_text(encoding="utf8"),
                   sources[SCRIPT].read_text(encoding="utf8"))
    if interactive_tier is None:
        edits = preview(*source_data, token)
    else:
        edits = interactive_preview(*source_data, load(sources[TRANSITION]), sources[STARTUP].read_text(encoding="utf8"),
                                    token, initial_tier=interactive_tier)
    if matrix:
        from .room_graphics_restart import label_restart
        inputs = edits[ENTRY]["runtime"]["input"]
        require(not inputs["room-ui-hide"] and not any(292 in keys for keys in inputs.values()), "Hide key collision")
        inputs["room-ui-hide"] = [292]
        edits[SCRIPT] = label_restart(edits[SCRIPT])
    media = {}
    if picture_source is not None:
        from .room_picture_pack import overlay
        edits, media = overlay(picture_source, ENGINE / "assets_private/npr-room-dev", sources, edits,
                               progression=picture_progression)
        private += sum(path.stat().st_size for path, _ in media.values())
    optional = {}
    if main_source is not None:
        from .room_main_story import assemble
        edits, voices, optional["mainVoices"] = assemble(
            main_source, ENGINE / "assets_private/npr-room-dev", sources, edits, media)
        optional["storyWindows"] = True
        media.update(voices)
        private += sum(path.stat().st_size for path, _ in voices.values())
    if script_tables:
        from .room_script_data import assemble, encode
        mounted = {name: files[prefix + name] for name in sources}
        mounted.update({name: digest for name, (_, digest) in media.items()})
        merged = assemble(main_source, ENGINE / "assets_private/npr-room-dev", edits, mounted)
        if phase_voice:
            from .room_phase_voice import assemble as add_phase_voice
            merged, voices = add_phase_voice(ENGINE / "assets_private/npr-room-dev", sources, merged, mounted)
            media.update(voices)
            private += sum(path.stat().st_size for path, _ in voices.values())
            optional["phaseVoices"] = sorted(voices)
        if rest_voice:
            from .room_rest_voice import assemble as add_rest_voice
            mounted.update({name: digest for name, (_, digest) in media.items()})
            merged, voices = add_rest_voice(main_source, ENGINE / "assets_private/npr-room-dev",
                                            sources, merged, mounted)
            media.update(voices)
            private += sum(path.stat().st_size for path, _ in voices.values())
            optional["restVoices"] = sorted(voices)
        if extra_story:
            from .room_extra_story import assemble as add_extra
            mounted.update({name: digest for name, (_, digest) in media.items()})
            merged, voices = add_extra(main_source, ENGINE / "assets_private/npr-room-dev", sources, merged, mounted)
            media.update(voices)
            private += sum(path.stat().st_size for path, _ in voices.values())
            optional["extraVoices"] = sorted(voices)
        if small_talk:
            from .room_smalltalk import assemble as add_small_talk
            mounted.update({name: digest for name, (_, digest) in media.items()})
            merged, voices = add_small_talk(main_source, ENGINE / "assets_private/npr-room-dev",
                                            sources, merged, mounted)
            media.update(voices)
            private += sum(path.stat().st_size for path, _ in voices.values())
            optional["smallTalkVoices"] = sorted(voices)
        private += sum(len(encode(merged[k])) for k in merged.keys() - edits.keys())
        edits = merged
        optional["scriptTables"] = True
    if environment_shop:
        from .room_environment_shop import AMBIENT, assemble
        edits, optional["environmentShop"] = assemble(
            main_source, ENGINE / "assets_private/npr-room-dev", sources, edits)
        private += len(edits[AMBIENT].encode("utf8")) - sources[AMBIENT].stat().st_size
    elif main_source is not None:
        from .room_story_windows import AMBIENT, scope_city
        edits[AMBIENT] = scope_city(sources[AMBIENT].read_text(encoding="utf8"))
        data = edits[AMBIENT].encode("utf8")
        optional["storyWindowControl"] = hashlib.sha256(data).hexdigest()
        private += len(data) - sources[AMBIENT].stat().st_size
    if desktop_layout:
        from .room_graphics_panel import desktop_panel
        from .room_graphics_defaults import graphics_defaults
        panel = desktop_panel(edits[ENTRY], edits[UI], edits[SCRIPT])
        edits[ENTRY], edits[UI], edits[SCRIPT] = graphics_defaults(*panel)
    require(links.keys().isdisjoint(edits), "Mutable file selected for sharing")
    if interactive_tier is not None:
        # An editable, long-lived preview must have no write path back to the approved media.
        private += shared
        shared = 0
        links.clear()
    project.mkdir()

    def install(rel):
        path = sources.get(rel)
        target = project / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        if rel in media:
            with target.open("xb") as dest, media[rel][0].open("rb") as src:
                shutil.copyfileobj(src, dest)
        elif rel in links:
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
        if rel in media:
            require(digest == media[rel][1], "Story copy mismatch: " + rel)
        elif rel not in edits and path.suffix != ".azmeta":
            require(digest == files[prefix + rel], "Copy mismatch: " + rel)
        return rel, digest

    names = dict.fromkeys([*sources, *edits, *media])
    with ThreadPoolExecutor(max_workers=4) as pool:
        pinned = dict(pool.map(install, names))
    save_json(project.parent / "inputs.json", pinned)
    return pinned, dict(privateSourceBytes=private, linkedBytes=shared, mediaCount=len(links), files=len(pinned),
                        inputs=sha(project.parent / "inputs.json"), overrides=sorted(edits.keys() | media.keys()),
                        retainSourceSnapshot=False,
                        entities=len(edits[LEVEL]["nodes"]), renderSettings=edits[LEVEL]["renderSettings"], **optional)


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
    _, code = launch_capture(folder, profile, project, exe, resources, runtime, deadline, actions, ["--hud"])
    return measure_legacy(folder, code)


def validation_environment(enabled):
    if not enabled:
        return {}
    return dict(VK_LAYER_SYNCVAL_SUBMIT_TIME_VALIDATION="1", VK_LAYER_REPORT_FLAGS="error,warn,info",
                VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LAYER_VALIDATE_SYNC="1",
                VK_LOADER_DEBUG="error,layer")


def check_sync_log(raw):
    require(b'Inserted device layer "VK_LAYER_KHRONOS_validation"' in raw
            and b"Khronos Validation Layer Active" in raw
            and b"Current Enables: VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in raw
            and not any(mark in raw for mark in (b"VUID-", b"SYNC-HAZARD", b"Validation Error",
                                                 b"VK_ERROR_DEVICE_LOST", b"UNASSIGNED-Threading")),
            "Vulkan validation layer missing or reported errors")


def launch_capture(folder, profile, project, exe, resources, runtime, deadline, actions, options, *, validate=False):
    save_json(folder / "actions.json", dict(schemaVersion=1, actions=actions))
    args = list(map(str, [exe, "--project", project / ENTRY, "--resource-root", resources,
                          "--save-root", profile, "--width", 1280, "--height", 720, "--headless",
                          "--fixed-frame-step", "--capture-fps", 60, *options, "--game-actions", folder / "actions.json",
                          "--runtime-report", folder / "runtime.json", "--capture-dir", folder / "frames",
                          "--capture-frames", FRAMES, "--gpu-pass-timing", "--gpu-timing-output", folder / "timing.json"]))
    env = {k: v for k, v in os.environ.items() if not k.startswith(("AZURERENDER_", "VK_"))}
    system = os.environ["SystemRoot"]
    env.update(PATH=f"{runtime};{system}\\System32;{system}", TMP=str(folder), TEMP=str(folder),
               VK_LOADER_DRIVERS_SELECT="*nv-vk64*", AZURERENDER_RESOURCE_ROOT=str(runtime),
               AZURERENDER_REUSE_LEVEL_COMPONENTS="1")
    env.update(validation_environment(validate))
    save_json(folder / "command.json", args)
    power = ctypes.create_string_buffer(12)
    require(ctypes.windll.kernel32.GetSystemPowerStatus(power) and power.raw[0] == 1, "AC required")
    require(deadline - time.monotonic() >= 40, "Insufficient dispatch time")
    with (folder / "player.log").open("xb") as log:
        proc = subprocess.run(args, cwd=folder, env=env, stdout=log, stderr=subprocess.STDOUT,
                              timeout=deadline - time.monotonic())
    raw = (folder / "player.log").read_bytes()
    require(proc.returncode == 0 and b"Allocator after unload: buffers=0 images=0" in raw, "Player unload failed")
    require(not any(error in raw for error in (b"Validation Error", b"VUID-", b"[warning][game-ui]", b"[error]")),
            "Player diagnostics")
    if validate:
        check_sync_log(raw)
    return args, proc.returncode


def measure_legacy(folder, code):
    require(code == 0, "Player did not exit successfully")
    state = load(folder / "runtime.json")
    require(not state["scriptErrors"] and not state["presentationErrors"] and state["activeScripts"] == 8
            and state["replayedActions"] == 4 and not state["replayDelayedFrames"] and state["uiDrawCalls"],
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
                      log=sha(folder / "player.log"), exitCode=code, unloaded=True)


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


MATRIX_PLAN = "dec214f55e09f16a078b587798d46544b521eb24aaee413c70f021b5c9d01cb0"
VIEWS = {"scene": 292, "panel": 290}
# Regions on the detached Room's 720p camera only. Never score against unrelated original pixels.
REGIONS = {"lamp": (90, 150, 242, 243), "cup": (136, 485, 269, 606),
           "glasses": (633, 224, 806, 334), "collar": (663, 364, 837, 511),
           "chair": (934, 289, 1089, 568), "window": (273, 6, 584, 187)}


def matrix_actions(view):
    require(view in VIEWS, "Unknown Room view")
    return [dict(frame=i, action="key", key=VIEWS[view], down=i == 1) for i in (1, 2)]


def matrix_host(manifest, digest):
    """The caller pins a local inventory from the integrated build, including all sibling DLLs and SPIR-V."""
    from .room_graphics_restart import strict_json
    checked(manifest, digest)
    data = strict_json(manifest.read_bytes())
    exe, resources, runtime = (Path(data[k]) for k in ("player", "resources", "runtime"))
    paths = {Path(k): v for k, v in data["files"].items()}
    require(len(paths) == len(data["files"]) and exe.name == "AzurePlayer.exe" and exe in paths,
            "Ambiguous player manifest")
    for path in (exe, resources, runtime, *paths):
        require(path.is_absolute() and path == path.resolve(strict=True) and path.is_relative_to(ENGINE / "build")
                and ".." not in path.parts, "Redirected player dependency")
    shaders = set((resources / "shaders").glob("*.spv"))
    dlls = set(runtime.glob("*.dll")) | set(exe.parent.glob("*.dll"))
    require({"fsr1_easu.frag.spv", "fsr1_rcas.frag.spv", "scene_multisample_display_resolve.frag.spv",
             "scene_multisample_resolve.frag.spv"} <= {p.name for p in shaders}
            and {"lua.dll", "rmlui.dll"} <= {p.name.lower() for p in dlls}
            and (dlls | shaders) <= paths.keys(), "Incomplete player handoff")
    verify_files(paths)
    return exe, resources, runtime


def matrix_root(run, *, plan=True):
    require(run.is_absolute() and run.resolve(strict=True) == run and run.parent == ENGINE / "build/runs"
            and "-room-c411-" in run.name and run.stat().st_file_attributes & stat.FILE_ATTRIBUTE_COMPRESSED,
            "Expected isolated compressed matrix run")
    budget = load(run / "budget.json")
    require(budget["allowed"] is True and 0 < budget["plannedBytes"] <= 1024 * MIB
            and shutil.disk_usage(run).free >= 60 * 1024**3 + budget["plannedBytes"], "Disk or run budget")
    if plan:
        checked(run / "matrix/plan.json", MATRIX_PLAN)
    return budget["plannedBytes"]


def prepare_room(run, installation):
    require(matrix_root(run) >= 512 * MIB, "Insufficient recording budget")
    root, files, lock = approved(installation)
    folder = run / "room"
    folder.mkdir()
    token = "c411-" + uuid.uuid4().hex
    pinned, preparation = materialize(root, files, lock, folder / "p", token, matrix=True)
    verify_files({folder / "p" / rel: digest for rel, digest in pinned.items()})
    proof = folder / "prepared.json"
    save_json(proof, dict(project=token, source=PROJECT, plan=MATRIX_PLAN, **preparation))
    print(sha(proof))


def check_project(run, prepared):
    proof = run / "room/prepared.json"
    checked(proof, prepared)
    info = load(proof)
    token = info["project"]
    index = proof.parent / "inputs.json"
    checked(index, info["inputs"])
    pinned = load(index)
    project = proof.parent / "p"
    require(info["source"] == PROJECT and info["plan"] == MATRIX_PLAN and token == "c411-" + uuid.UUID(token[5:]).hex
            and len(pinned) == 3412 and load(project / ENTRY)["id"] == token, "Unexpected detached Room")
    verify_files({project / k: digest for k, digest in pinned.items()})
    return project, token


def prepare_controls(run):
    from .room_graphics_restart import CONTROL_KEYS, control_case
    matrix_root(run)
    folder = run / "controls"
    folder.mkdir()
    for name in CONTROL_KEYS:
        case = control_case(name)
        root = folder / name
        root.mkdir()
        save_json(root / "case.json", case)
        print(name, sha(root / "case.json"))


def control_settings(case, cfg):
    from .room_graphics_restart import CONTROL_KEYS, control_case, matrix_case
    if "reference" not in case:
        return cfg
    name = case["name"]
    require(case == control_case(name) and cfg == matrix_case(*case["slot"]["payload"][1:])["config"],
            "Unexpected control preset")
    key = CONTROL_KEYS[name]
    value = case["config"]["values"][key]
    return dict(cfg, values={**cfg["values"], key: value})


def case_paths(run, name, view):
    from .room_graphics_restart import CONTROL_KEYS, control_case, matrix_case, strict_json
    if name in CONTROL_KEYS:
        folder = run / "controls" / name / view
        require(view == "scene" and folder.resolve() == folder, "Invalid control view")
        case = control_case(name)
        document = strict_json((folder.parent / "case.json").read_bytes())
        require(document == case, "Control changed")
        return case, folder
    require(view in VIEWS, "Unknown view")
    case = next((c for c in load(run / "matrix/plan.json")["cases"] if c["name"] == name), None)
    require(case and case == matrix_case(*case["slot"]["payload"][1:]), "Unknown or altered case")
    case_root = run / "matrix" / name
    folder = case_root / view
    require(folder.resolve() == folder and case_root.resolve(strict=True) == case_root, "Redirected case")
    return case, folder


def scene_signature(capture, runtime):
    import hashlib
    import json
    require(capture["diagnosticView"] == "beauty" and runtime["scene"] == "room"
            and runtime["fixedSteps"] == 8 and len(runtime["nodes"]) == 616
            and runtime["animations"] and capture["fps"] == 60 and capture["hudEnabled"] is False,
            "Unexpected time, HUD or scene")

    def digest(source, fields):
        raw = json.dumps({k: source[k] for k in fields}, sort_keys=True, separators=(",", ":"), allow_nan=False)
        return hashlib.sha256(raw.encode()).hexdigest()
    return dict(camera=digest(capture, ("qaCameraPosition", "qaCameraTarget", "cameraLens", "cameraProjection",
                                        "cameraUp", "qaExposureEv", "qaLight", "qaLightScan", "gradeSettings",
                                        "nprLighting", "shadowSettings", "shadowDistance", "materialInventory")),
                pose=digest(runtime, ("nodes", "animations", "animationFrames", "fixedSteps", "scene", "levelRevision")))


def pass_evidence(case, capture, runtime, timing):
    rows = timing["gpuPassTimings"]
    times = {row["name"]: row for row in rows}
    require(len(times) == len(rows), "Duplicate GPU timing")
    names = ["character-shadow", "shadow-tile-bounds", "character-main"]
    samples = case["samples"]
    if samples > 1:
        names.extend(("character-opaque-resolve", "main-multisample-resolve"))
    if case["upscaler"] == "fsr1-easu-rcas":
        names.append("fsr1-easu")
    elif "fsr1-easu" in times:
        raise ValueError("Unexpected EASU execution")
    require(all(capture[key] == samples and type(capture[key]) is int
                for key in ("snapshotRasterizationSamples", "outlineMaskSamples")), "Character sample mismatch")
    require(all(key in times and type(times[key]["samples"]) is int and 0 < times[key]["samples"] <= FRAMES
                and type(times[key]["averageMs"]) in (int, float) and times[key]["averageMs"] >= 0
                for key in names), "Missing render pass samples")
    # The disabled layout still clears the placeholder. A timestamp does not count shadow draws.
    layout = runtime["mainLightShadow"]
    require(all(type(layout.get(k)) is type(v) and layout[k] == v for k, v in case["shadow"].items()),
            "Shadow layout mismatch")
    size = layout["tileSize"]
    return dict(reported=layout, expectedTiles=[[i % 2 * size, i // 2 * size, size, size]
                for i in range(layout["activeCascades"])], observedViewports=None,
                timings={key: times[key] for key in names})


def verify_view(folder, case, view, token):
    from .room_graphics_restart import verify_recording, strict_json
    proof = strict_json((folder / "before.json").read_bytes())
    save = folder / "save" / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
    observation = verify_recording(folder, *case["slot"]["payload"][1:], save, proof["save"], panel=view == "panel",
                                   control=case["name"] if "reference" in case else None)
    capture = strict_json((folder / "frames/capture_manifest.json").read_bytes())
    runtime = strict_json((folder / "runtime.json").read_bytes())
    timing = strict_json((folder / "timing.json").read_bytes())
    require(strict_json((folder / "actions.json").read_bytes()) == dict(schemaVersion=1, actions=matrix_actions(view))
            and strict_json((folder / "engine-settings.json").read_bytes()) == case["config"], "Input drift")
    return dict(observation=observation, signature=scene_signature(capture, runtime), proof=proof,
                gpu=capture["gpu"], evidence=pass_evidence(case, capture, runtime, timing),
                hashes={n: sha(folder / n) for n in ("player.log", "timing.json", "command.json", "actions.json",
                                                    "engine-settings.json", "before.json")})


def capture_case(run, name, view, prepared, manifest, digest, *, stop_at=None, validate=False):
    from .room_graphics_restart import guarded_read, settings
    deadline = time.monotonic() + (129 if validate and stop_at is not None else 116)
    if stop_at is not None:
        deadline = min(deadline, stop_at)
    limit = matrix_root(run)
    case, folder = case_paths(run, name, view)
    project, token = check_project(run, prepared)
    exe, resources, runtime = matrix_host(manifest, digest)
    check_room_size(run, limit, 48 * MIB)
    require(deadline - time.monotonic() >= 42, "Insufficient time for a separate launch")
    folder.mkdir()
    profile = folder / "save"
    save = profile / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
    save.parent.mkdir(parents=True)
    save_json(save, case["slot"])
    before = snapshot(save)
    cfg, status = settings(b'{"schemaVersion":1,"values":{}}', guarded_read(save, 4096))
    cfg = control_settings(case, cfg)
    require(status == "saved" and cfg == case["config"], "Save-to-layer mismatch")
    save_json(folder / "engine-settings.json", cfg)
    save_json(folder / "before.json", dict(save=before, prepared=prepared, host=digest, player=sha(exe)))
    args, code = launch_capture(folder, profile, project, exe, resources, runtime, deadline, matrix_actions(view),
                                ["--project-settings", folder / "engine-settings.json"], validate=validate)
    result = verify_view(folder, case, view, token)
    require(code == 0 and load(folder / "command.json") == args, "Player command or exit mismatch")
    check_room_size(run, limit, MIB)
    save_json(folder / "result.json", result)
    print(name, view, sha(folder / "result.json"))


def check_room_size(run, limit, reserve):
    private = sum(p.stat().st_size for p in run.rglob("*") if p.is_file() and p.stat().st_nlink == 1)
    require(private + reserve <= limit, "Private byte budget exceeded")


def read_pixels(folder):
    from PIL import Image
    import numpy as np
    with Image.open(folder / "frames/frame_000008.png") as im:
        require(im.size == (1280, 720), "Expected 720p")
        return np.asarray(im.convert("RGB"))


def region_metrics(native, test):
    """All deltas are in encoded RGB levels on a 0..255 scale. Edges use the native frame only."""
    import numpy as np
    require(native.shape == test.shape and native.ndim == 3 and native.shape[2] == 3
            and min(native.shape[:2]) >= 3 and native.dtype == test.dtype == np.uint8, "Invalid RGB pair")
    a, b = native.astype(np.float32), test.astype(np.float32)

    def planes(rgb):
        y = rgb @ np.array([.2126, .7152, .0722], dtype=np.float32)
        mid = y[1:-1, 1:-1]
        edge = np.hypot(y[1:-1, 2:] - y[1:-1, :-2], y[2:, 1:-1] - y[:-2, 1:-1]) * .5
        detail = abs(4 * mid - y[2:, 1:-1] - y[:-2, 1:-1] - y[1:-1, 2:] - y[1:-1, :-2])
        return y, edge, detail
    ya, ea, da = planes(a)
    yb, eb, db = planes(b)
    edges = ea >= 12

    def edge_mean(values):
        return float(values[edges].mean()) if edges.any() else None
    return dict(rgbBias=(b - a).mean(axis=(0, 1)).tolist(), rgbMae=float(abs(b - a).mean()),
                nativeLuma=float(ya.mean()), testLuma=float(yb.mean()), lumaMae=float(abs(yb - ya).mean()),
                nativeEdgePixels=int(edges.sum()), edgeMae=edge_mean(abs(eb - ea)),
                nativeEdge=edge_mean(ea), testEdge=edge_mean(eb),
                nativeDetail=float(da.mean()), testDetail=float(db.mean()), detailMae=float(abs(db - da).mean()))


def compare_regions(native, test):
    return {key: region_metrics(native[y:v, x:u], test[y:v, x:u]) for key, (x, y, u, v) in REGIONS.items()}


def ui_difference(scene, panel):
    import numpy as np
    require(scene.shape == panel.shape == (720, 1280, 3), "UI pair size mismatch")
    mask = abs(panel.astype(np.int16) - scene.astype(np.int16)).max(axis=2) > 3
    inside = mask[48:568, 323:957].mean()
    outside = mask[150:570, 130:300].mean()
    clock = mask[65:175, 1100:1220].mean()
    require(inside > .50 and clock > .50 and outside < .02, "Missing panel, clock still visible or scene drift")
    return mask, dict(panelFraction=float(inside), controlFraction=float(outside), clockFraction=float(clock),
                      changedPixels=int(mask.sum()))


def checked_view(folder, case, view, token, prepared, digest, identity):
    result = verify_view(folder, case, view, token)
    require(result == load(folder / "result.json") and result["proof"]["prepared"] == prepared
            and result["proof"]["host"] == digest, "Recording changed or mixed builds")
    stamp = result["signature"], result["gpu"], result["proof"]["player"]
    require(identity is None or stamp == identity, "Camera, pose, device or player mismatch: " + case["name"] + "/" + view)
    return stamp


def summarize(run, prepared, digest):
    from PIL import Image
    limit = matrix_root(run)
    _, token = check_project(run, prepared)
    check_room_size(run, limit, 4 * MIB)
    results = {}
    identity = None
    for case in load(run / "matrix/plan.json")["cases"]:
        name = case["name"]
        for view in VIEWS:
            _, folder = case_paths(run, name, view)
            identity = checked_view(folder, case, view, token, prepared, digest, identity)
        scene, panel = (read_pixels(folder.parent / key) for key in VIEWS)
        _, ui = ui_difference(scene, panel)
        ref = matrix_native(case)
        native = read_pixels(run / "matrix" / ref / "scene")
        results[name] = dict(native=ref, ui=ui, regions=compare_regions(native, scene),
                             reports={key: sha(folder.parent / key / "result.json") for key in VIEWS})
    target = run / "comparison"
    target.mkdir()
    for name, data in results.items():
        root = run / "matrix" / name
        mask, _ = ui_difference(read_pixels(root / "scene"), read_pixels(root / "panel"))
        output = target / (name + ".png")
        Image.fromarray(mask).save(output)
        data["mask"] = sha(output)
    save_json(target / "results.json", dict(identity=identity, cases=results, regions=REGIONS, originalPairs=0,
              referenceSources=load(run / "matrix/plan.json")["sources"]))
    print(sha(target / "results.json"))


def matrix_native(case):
    return "q%d-s100" % case["slot"]["payload"][1]


def control_metrics(name, baseline, variant, native):
    import numpy as np
    from .room_graphics_restart import CONTROL_KEYS
    require(name in CONTROL_KEYS and native.shape == baseline.shape == variant.shape == (720, 1280, 3),
            "Unexpected control input")
    regions = compare_regions(baseline, variant)
    for key, (x, y, u, v) in REGIONS.items():
        delta = variant[y:v, x:u].astype(np.int16) - baseline[y:v, x:u].astype(np.int16)
        change = abs(delta).max(axis=2) > 3
        regions[key]["changedPixels"] = int(change.sum())
        if name == "shadow-off":
            bias = delta @ np.array([.2126, .7152, .0722])
            regions[key].update(brighterPixels=int((bias > 3).sum()), darkerPixels=int((bias < -3).sum()))
    result = dict(comparedKey=CONTROL_KEYS[name], regions=regions,
                  signalObserved=any(values["changedPixels"] > 0 for values in regions.values()))
    if name == "linear":
        result["againstNative"] = dict(fsr=compare_regions(native, baseline), linear=compare_regions(native, variant))
    return result


def compare_controls(run, prepared, digest):
    from .room_graphics_restart import CONTROL_KEYS
    limit = matrix_root(run)
    _, token = check_project(run, prepared)
    check_room_size(run, limit, MIB)
    frames, sources, reports = {}, {}, {}
    identity = None
    for name in ("q2-s100", "q2-s50", *CONTROL_KEYS):
        case, folder = case_paths(run, name, "scene")
        identity = checked_view(folder, case, "scene", token, prepared, digest, identity)
        frames[name] = read_pixels(folder)
        sources[name] = sha(folder / "result.json")
        if name in CONTROL_KEYS:
            ref = case["reference"]
            metrics = control_metrics(name, frames[ref], frames[name], frames["q2-s100"])
            reports[name] = dict(reference=ref, **metrics)
        else:
            panel = folder.parent / "panel"
            checked_view(panel, case, "panel", token, prepared, digest, identity)
            sources[name + "-panel"] = sha(panel / "result.json")
            ui_difference(frames[name], read_pixels(panel))
    target = run / "controls/results.json"
    save_json(target, dict(identity=identity, sources=sources, comparisons=reports, originalPairs=0))
    print(sha(target))


def matrix_main(argv):
    from .room_graphics_restart import prepare_matrix
    parser = argparse.ArgumentParser(description="C4.11 isolated Room matrix")
    parser.add_argument("--run", required=True, type=Path)
    commands = parser.add_subparsers(dest="action", required=True)
    commands.add_parser("plan").add_argument("--recovery", type=Path, required=True)
    commands.add_parser("prepare").add_argument("--installation", type=Path, required=True)
    commands.add_parser("controls")
    record = commands.add_parser("record")
    record.add_argument("--case", required=True)
    record.add_argument("--view", choices=VIEWS, required=True)
    record.add_argument("--host", type=Path, required=True)
    record.add_argument("--validate-sync", action="store_true",
                        help="Require Vulkan synchronization validation and verify layer activation in the player log")
    for p in (record, commands.add_parser("summarize"), commands.add_parser("compare-controls")):
        p.add_argument("--prepared", required=True)
        p.add_argument("--digest", required=True)
    args = parser.parse_args(argv)
    run = args.run.absolute()
    if args.action == "plan":
        matrix_root(run, plan=False)
        prepare_matrix(run, args.recovery)
        matrix_root(run)
    elif args.action == "prepare":
        prepare_room(run, args.installation)
    elif args.action == "controls":
        prepare_controls(run)
    elif args.action == "compare-controls":
        compare_controls(run, args.prepared, args.digest)
    elif args.action == "record":
        capture_case(run, args.case, args.view, args.prepared, args.host, args.digest, validate=args.validate_sync)
    else:
        summarize(run, args.prepared, args.digest)


if __name__ == "__main__":
    if sys.argv[1:2] == ["matrix"]:
        sys.exit(matrix_main(sys.argv[2:]))
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("installation", "host", "binding", "recovery", "run"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--resume", help="SHA-256 of a prepared receipt interrupted before process creation")
    args = parser.parse_args()
    run_live(args.installation.resolve(), args.host.resolve(), args.binding.resolve(), args.recovery.resolve(),
             args.run.absolute(), args.resume)
