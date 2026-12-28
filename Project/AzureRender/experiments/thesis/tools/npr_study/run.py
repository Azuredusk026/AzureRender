"""Rehearse an existing Azure project. A rehearsal never enters the thesis benchmark data."""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[3]
PROJECT = ENGINE / "projects/npr-study"


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return path


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def preview(frame, **values):
    return {"frame": frame, "command": "edit", "operation": "npr.preview", "parameters": values}


def scene(frame, index):
    name = read(PROJECT / "npr-study.json")["scenes"][index]["file"]
    return {"frame": frame, "command": "edit", "operation": "document.open", "parameters": {"path": name}}


def test_sequence():
    actions = [scene(5, 1)]
    actions += [preview(8+2*i, layer=i+1) for i in range(5)]
    actions += [preview(18, layer=0, outline=False), scene(20, 2),
                preview(24, path=1), preview(28, path=2), preview(32, path=0), scene(35, 0)]
    return actions


def layer_matrix():
    # A single frozen shot, three paths, six views and both outline settings.
    # Repeating each condition for two frames also detects stale path or camera state.
    actions = [scene(2, 2)]
    for i in range(36):
        actions.append(preview(4+2*i, path=i%3, layer=i//3%6, outline=i < 18))
    return actions


def clicks(legacy_menu=False):
    controls = [(4, "freeze"), (13, "scene.1"),
                (19, "layer.2"), (23, "layer.3"), (27, "layer.4"), (31, "layer.5"),
                (35, "layer.0"), (39, "outline"), (48, "scene.2"),
                (54, "path.1"), (58, "path.2"), (62, "metrics")]
    if legacy_menu:
        controls = sorted([*controls, (8, "scenes"), (43, "scenes")])
    return [{"frame": frame, "action": "click", "target": "npr." + target} for frame, target in controls]


def startup(hidden):
    if os.name != "nt" or not hidden:
        return None
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    return startup


def renderdoc(args, command, environment):
    out = args.output
    worker = HERE / "renderdoc_worker.py"
    operations = ("replay",) if args.mode == "replay" else ("capture", "replay")
    for operation in operations:
        request = {"operation": operation, "output": str(out), "timeout": args.timeout,
                   "command": command, "arguments": subprocess.list2cmdline(command[1:]), "frames": [9, 19, 29]}
        env = environment.copy()
        if operation == "capture":
            # Keep the layer scope local to this child. Use only the specified RenderDoc installation.
            request["layerDirectory"] = str(args.renderdoc.parent)
        else:
            source = args.captures.resolve(strict=True) if args.mode == "replay" else out
            request["files"] = [str((source / f"editor_frame{frame}.rdc").resolve(strict=True))
                                for frame in request["frames"]]
        env["AZURE_NPR_REVIEW_REQUEST"] = str(write(out / (operation + "-request.json"), request))
        with (out / (operation + ".log")).open("w", encoding="utf-8") as log:
            script = out / "bootstrap.py"
            script.write_text(
                "import os, traceback\n"
                "try:\n"
                f"    with open({str(worker)!r}, encoding='utf8') as f: exec(compile(f.read(), {str(worker)!r}, 'exec'), globals())\n"
                "except BaseException:\n"
                f"    with open({str(out/'exception.log')!r},'w',encoding='utf8') as f: f.write(traceback.format_exc())\n"
                "    os._exit(1)\n", encoding="utf-8")
            result = subprocess.run([str(args.renderdoc), "--python", str(script)],
                env=env, cwd=out, startupinfo=startup(True), stdout=log, stderr=subprocess.STDOUT,
                timeout=args.timeout+45)
        if (out / "exception.log").is_file():
            raise RuntimeError((out / "exception.log").read_text(encoding="utf-8"))
        report = read(out / (operation + ".json"))
        if result.returncode or report["status"] != "passed":
            raise RuntimeError(report.get("error", "RenderDoc " + operation + " failed"))


def native_reference(out, local):
    # Match the clear value: the two pipelines use different studio backdrops.
    # All material, camera, lighting, animation and outline settings stay constant.
    root = out / "native"
    assets = root / "assets"
    inputs = (PROJECT / "assets/local").resolve(strict=True)
    for entry in read(PROJECT / "inputs.json")["files"]:
        source = (inputs / entry["target"]).resolve(strict=True)
        if not source.is_relative_to(inputs) or digest(source) != entry["sha256"]:
            raise ValueError("Unverified local input")
        target = assets / "local" / source.relative_to(inputs)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    files = ["project.azureproject", "npr-study.json", "config/engine-settings.json", "assets/idle.json"]
    study = read(PROJECT / "npr-study.json")
    if "posePreset" in study:
        name = study["posePreset"]["name"]
        if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z0-9_-]{1,40}", name):
            raise ValueError("Invalid expression preset name")
        files.append(f"config/expression-{name}.json")
    for name in files:
        target = root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(PROJECT / name, target)
    for level in (PROJECT / "assets").glob("*.azurelevel"):
        data = read(level)
        if data["renderSettings"]["pipelineId"] != "character.npr":
            raise ValueError("Unexpected source pipeline")
        data["renderSettings"]["background"] = False
        if not local:
            data["renderSettings"]["pipelineId"] = "character"
        write(assets / level.name, data)
    return root


def run(args, receipt):
    out = args.output
    mode = args.mode
    env = os.environ.copy()
    env.update(VK_LOADER_LAYERS_DISABLE="~implicit~",
               AZURERENDER_RESOURCE_ROOT=str(args.exe.parent),
               AZURERENDER_EDITOR_CONFIG=str(out / "config"))
    for key in ("AZURERENDER_EDITOR_UI_ACTIONS", "VK_INSTANCE_LAYERS", "VK_LAYER_SETTINGS_PATH"):
        env.pop(key, None)
    project = native_reference(out, mode == "material") if mode in ("reference", "material") else PROJECT
    cmd = [args.exe, "--editor-project", project / "project.azureproject",
           "--editor-close-policy", "discard", "--width", str(args.width),
           "--height", str(args.height), "--runtime-report", out / "runtime.json"]
    if mode == "replay":
        renderdoc(args, [], env)
        return
    actions = []
    if mode in ("validate", "images", "ui", "matrix", "reference", "material"):
        count = {"ui": 70, "matrix": 79, "reference": 20, "material": 20}.get(mode, 40)
        cmd += ["--capture-dir", out / "frames", "--capture-frames", str(count), "--fixed-frame-step"]
        if mode in ("reference", "material"):
            actions = [scene(2, 2)]
            if mode == "material":
                actions += [preview(4, layer=1), preview(8, path=1), preview(12, path=2)]
        elif mode == "ui":
            archived = (args.exe.parent / "snapshot.json").is_file()
            env["AZURERENDER_EDITOR_UI_ACTIONS"] = str(write(out / "widgets.json", clicks(legacy_menu=archived)))
        else:
            actions = layer_matrix() if mode == "matrix" else test_sequence()
    elif mode == "trace":
        cmd += ["--smoke-frames", "120", "--fixed-frame-step"]
        actions = [scene(2, 2), preview(14, path=1), preview(24, path=2)]
    elif mode in ("pace", "validate-present"):
        cmd += ["--smoke-frames", str(args.frames), "--gpu-timing",
                "--gpu-timing-output", out / "timing.json"]
        if args.present_timing or mode == "validate-present":
            cmd += ["--present-timing"]
        if args.pass_profile:
            cmd += ["--gpu-pass-timing"]
        if args.path is not None:
            actions = [scene(2, 2), preview(5, path=args.path)]
        elif args.switch:
            for offset in range(0, args.cycles*1080, 1080):
                actions += [scene(offset+180, 1), scene(offset+360, 2), preview(offset+540, path=1),
                            preview(offset+720, path=2), preview(offset+900, path=0), scene(offset+1080, 0)]
    if mode in ("validate", "validate-present"):
        env["VK_INSTANCE_LAYERS"] = "VK_LAYER_KHRONOS_validation"
        env["VK_LAYER_SETTINGS_PATH"] = str(out)
        (out / "vk_layer_settings.txt").write_text(
            "khronos_validation.validate_sync = true\n"
            "khronos_validation.debug_action = VK_DBG_LAYER_ACTION_LOG_MSG\n"
            "khronos_validation.log_filename = " + (out/"validation.log").as_posix() + "\n"
            "khronos_validation.report_flags = error,warn,info\n", encoding="utf-8")
    if args.max_rate is not None:
        cmd += ["--set", "runtime.maxFrameRate=" + str(args.max_rate)]
    if actions:
        cmd += ["--editor-actions", write(out/"actions.json", actions)]
    cmd = list(map(str, cmd))
    receipt.update(command=cmd, editorSha256=digest(args.exe), sourceSha256=digest(Path(__file__)),
                   inputsSha256=digest(PROJECT / "inputs.json"),
                   settingsSha256=digest(PROJECT / "config/engine-settings.json"),
                   studySha256=digest(project / "npr-study.json"),
                   bundleSha256=digest(args.exe.parent / "snapshot.json") if (args.exe.parent / "snapshot.json").exists() else None,
                   loader={name: env.get(name) for name in ("VK_LOADER_LAYERS_DISABLE", "VK_LOADER_DRIVERS_SELECT")},
                   visible=args.show,
                   levels={p.name: digest(p) for p in sorted((project / "assets").glob("*.azurelevel"))})
    write(out/"run.json", receipt)
    if mode == "trace":
        renderdoc(args, cmd, env)
    else:
        with (out/"editor.log").open("w", encoding="utf-8") as log:
            process = subprocess.Popen(cmd, env=env, cwd=out, startupinfo=startup(not args.show),
                                       stdout=log, stderr=subprocess.STDOUT)
            try:
                receipt["pid"] = process.pid
                if args.presentmon:
                    # Scope the session to the child PID and use an independent ETW name.
                    watcher = [str(args.presentmon), "-process_id", str(process.pid),
                               "-no_top", "-dont_restart_as_admin",
                               "-session_name", "AzureNprStudy" + str(process.pid),
                               "-output_file", str(out / "present.csv"), "-terminate_on_proc_exit",
                               "-timed", str(args.timeout), "-terminate_after_timed"]
                    receipt["presentMon"] = {"sha256": digest(args.presentmon), "command": watcher}
                    with (out/"present.log").open("w", encoding="utf-8") as trace:
                        monitor = subprocess.Popen(watcher, cwd=out, env=env, startupinfo=startup(True),
                                                   stdout=trace, stderr=subprocess.STDOUT)
                        try:
                            receipt["exitCode"] = process.wait(timeout=args.timeout)
                            receipt["presentMon"]["exitCode"] = monitor.wait(timeout=25)
                        finally:
                            if monitor.poll() is None:
                                monitor.terminate()
                                monitor.wait()
                else:
                    receipt["exitCode"] = process.wait(timeout=args.timeout)
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait()
            if receipt["exitCode"]:
                raise RuntimeError("Editor failed, see the isolated config/logs directory")
    if digest(args.exe) != receipt["editorSha256"]:
        raise ValueError("Executable changed during rehearsal")
    report = read(out/"runtime.json")
    receipt["study"] = report["nprStudy"]
    receipt["uiErrors"] = report["editorWorkspace"]["uiErrors"]
    if receipt["uiErrors"] or not receipt["study"]["active"]:
        raise RuntimeError("Editor rejected a study action")
    if args.presentmon and (receipt["presentMon"]["exitCode"] or not (out/"present.csv").is_file()):
        raise RuntimeError("PresentMon did not produce a display trace. Host and GPU results retained separately.")
    if mode in ("validate", "validate-present"):
        validation = (out/"validation.log").read_text(encoding="utf-8")
        if "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" not in validation:
            raise RuntimeError("Synchronization validation was not enabled")
        if "Validation Error:" in validation or "Validation Warning:" in validation:
            raise RuntimeError("See validation.log")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["images", "ui", "matrix", "reference", "material", "validate", "validate-present", "pace", "trace", "replay"])
    parser.add_argument("--exe", type=Path, default=ENGINE/"build/ninja-msvc-release/AzureRender.exe")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--renderdoc", type=Path)
    parser.add_argument("--captures", type=Path)
    parser.add_argument("--width", type=int, default=1920)
    parser.add_argument("--height", type=int, default=1080)
    parser.add_argument("--show", action="store_true")
    parser.add_argument("--presentmon", type=Path)
    parser.add_argument("--max-rate", type=int)
    parser.add_argument("--pass-profile", action="store_true")
    parser.add_argument("--present-timing", action="store_true")
    parser.add_argument("--timeout", type=int, default=2100)
    parser.add_argument("--frames", type=int, default=1320)
    parser.add_argument("--path", type=int, choices=[0, 1, 2])
    parser.add_argument("--switch", action="store_true")
    parser.add_argument("--cycles", type=int, default=1)
    args = parser.parse_args()
    args.output = args.output.resolve()
    args.exe = args.exe.resolve(strict=True)
    if args.mode in ("trace", "replay"):
        if not args.renderdoc or args.renderdoc.name.lower() != "qrenderdoc.exe":
            parser.error("Use --renderdoc with qrenderdoc.exe")
        args.renderdoc = args.renderdoc.resolve(strict=True)
        if args.mode == "replay" and not args.captures:
            parser.error("Specify the capture directory with --captures")
    if args.mode not in ("pace", "validate-present") and (args.path is not None or args.switch):
        parser.error("Use --switch or --path with a pacing run")
    if min(args.width, args.height, args.timeout) < 1:
        parser.error("Use positive dimensions and timeout")
    if args.mode in ("pace", "validate-present") and not 120 < args.frames <= 8192:
        parser.error("Use 121 to 8192 frames for a complete report")
    if args.mode == "validate-present" and not args.show:
        parser.error("Presentation validation requires a visible window")
    if args.present_timing and (args.mode != "pace" or not args.show or args.presentmon or args.pass_profile):
        parser.error("Use --present-timing with a visible pace run, independently of the profiler")
    if args.pass_profile and (args.mode != "pace" or args.presentmon):
        parser.error("Profile separately with pace --pass-profile")
    if args.presentmon:
        if args.mode != "pace" or not args.show:
            parser.error("Use --presentmon with pace --show")
        args.presentmon = args.presentmon.resolve(strict=True)
    if args.cycles < 1 or (args.cycles != 1 and not args.switch):
        parser.error("Use --switch with a positive number of cycles")
    if args.switch and (args.path is not None or args.frames < 1080*args.cycles+180):
        parser.error("Allow 1080 frames per cycle plus 180 frames and no fixed path")
    args.output.mkdir(parents=True, exist_ok=False)
    receipt = {"schemaVersion": 1, "kind": "editor-rehearsal", "mode": args.mode, "status": "running",
               "startedUtc": datetime.datetime.now(datetime.timezone.utc).isoformat()}
    start = time.monotonic()
    try:
        run(args, receipt)
        receipt["status"] = "ran"
    except Exception as error:
        receipt["status"] = "failed"
        receipt["error"] = str(error)
        raise
    finally:
        receipt["wallSeconds"] = time.monotonic()-start
        write(args.output/"run.json", receipt)
    print(receipt["mode"], receipt["status"], receipt.get("study", {}).get("lightingDraws"))


if __name__ == "__main__":
    main()
