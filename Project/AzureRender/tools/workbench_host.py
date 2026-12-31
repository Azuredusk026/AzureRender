"""Owned editor process and evidence for the workbench GPU checks."""

from collections import Counter
from contextlib import contextmanager
import csv
import json
import math
import os
import re
import secrets
import subprocess
import time

import artifact_budget
from artifact_maintenance import database, digest, real_path, rows, write_json


# AzureRenderApp::kMaximumTimedPasses and localReadSamples_ use separate budgets.
TIMED_PASS_LIMIT = 64
AGGREGATE_NAME_LIMIT = 128
LOCAL_SAMPLE_LIMIT = 8192
PATH_NAMES = ("Traditional", "Subpasses", "Local Read (DRLR)")
CSV_PATHS = ("traditional", "subpasses", "dynamic")
GROUP_PATHS = dict(zip(("separatePasses", "subpassGroup", "dynamicLocalReadGroup"), PATH_NAMES))


def require(condition, message):
    if not condition:
        raise RuntimeError(str(message))


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def prepare(args):
    require(os.environ.get("AZURE_DISPATCH_SERIAL") == "1", "Run the GPU check through dispatch.py")
    args.output = real_path(args.output)
    args.exe = real_path(args.exe)
    args.project = real_path(args.project)
    for path in (args.output, args.exe, args.project):
        require("npr-study-live" not in path.as_posix().casefold().split("/"),
                "The frozen distribution cannot be used for tests")
    if args.project.is_dir():
        args.project = real_path(args.project / "project.azureproject")
    require(args.project.is_file() and args.exe.is_file(), "Expected an editor and a project manifest")
    root = args.project.parent
    out = args.output
    require(not out.exists() and not out.is_relative_to(root), "Choose a new output outside the project")
    run = next((p for p in out.parents if p.parent.name == "runs" and p.parent.parent.name == "build"), None)
    require(run and run.is_dir(), "Output must be a child of an active build/runs task")
    build = run.parent.parent
    with database(build) as db:
        require(rows(db).get(run.name, {}).get("status") == "active", "Unmanaged or inactive task")
    if args.mode in ("full", "host", "pose", "study"):
        require(run in root.parents, "Use an isolated project copy in this same task")
    if args.mode == "pose" and args.pose_shots:
        require(max(args.pose_shots) <= len(read(root / "npr-study.json")["scenes"]), "Pose shot not in this project")
    if args.mode == "study":
        manifest = read(root / "npr-study.json")
        require(manifest.get("editorChrome") == "study" and manifest.get("preservePathAcrossScenes") is True
                and manifest.get("posePreset", {}).get("showToggle") is False,
                "Use the prepared presentation copy for study checks")
    if args.mode == "full":
        config = real_path(root / "config")
        for name in ("workbench-presets.json", "expression-WorkbenchTest.json"):
            require(not real_path(config / name).exists(), "Use a fresh isolated project without test sidecars")
    captures = {"full": 18, "layout": 6, "paths": 4, "graph": 2, "host": 2, "pose": 24, "study": 42}
    planned = 64 * 2**20 + args.width * args.height * 4 * captures[args.mode]
    budget = artifact_budget.check(build, run=run, planned=planned)
    require(budget["allowed"], budget["reasons"])
    out.mkdir(parents=True)
    write_json(out / "budget.json", budget)


def level_hashes(project):
    root = project.parent
    files = {project}
    for entry in read(project)["mounts"]:
        directory = real_path(root / entry["path"])
        if "localPath" in entry:
            local = real_path(root / entry["localPath"])
            if local.exists():
                directory = local
        require(directory.is_relative_to(root) and directory.is_dir(), "Invalid project mount")
        for suffix in ("*.azurelevel", "*.azscene"):
            files.update(real_path(path) for path in directory.rglob(suffix))
    require(len(files) > 1, "No project levels found")
    return {p.relative_to(root).as_posix(): digest(p) for p in sorted(files)}


def valid_ms(value):
    return type(value) in (int, float) and math.isfinite(value) and value >= 0


def check_pass_timings(frame):
    """Only active execution positions within the timestamp budget may have a reading."""
    graph = frame["graph"]
    require(graph and graph["schemaVersion"] == 2 and graph["submission"] == frame["submission"] > 0,
            "Missing graph or mismatched submission")
    order, passes, times = graph["executionOrder"], graph["passes"], frame["passMs"]
    require(order and len(order) == len(set(order)) and
            all(type(i) is int and 0 <= i < len(passes) for i in order), "Invalid execution order")
    require(len(times) == len(passes), "Pass timestamps are not indexed by declaration")
    positions = {i: pos for pos, i in enumerate(order)}
    for i, item in enumerate(passes):
        require((item["id"], item["position"]) == (i, positions.get(i)), ("Invalid pass position", i, item))
        if positions.get(i, TIMED_PASS_LIMIT) < TIMED_PASS_LIMIT:
            require(valid_ms(times[i]), ("Missing timestamp", i, item["name"], times[i]))
        else:
            require(times[i] == -1, ("Unexpected timestamp for an inactive or over-budget pass", i, times[i]))
    timed = order[:TIMED_PASS_LIMIT]
    require(any(times[i] > 0 for i in timed), "No positive GPU pass duration")
    active = {GROUP_PATHS[g["mode"]] for g in graph["groups"] if g["members"] and g["members"][0] in positions}
    expected = "Mixed" if len(active) > 1 else next(iter(active), "Default")
    require(frame["path"] == expected, ("Displayed path does not match active groups", frame["path"], expected))
    return timed


def check_local_profile(study, telemetry, frames):
    recorded, retired = study["recordedFrames"], study["retired"]
    require(study["active"] and recorded == len(frames) == sum(study["lightingDraws"]),
            ("Local lighting frame count", recorded, len(frames), study["lightingDraws"]))
    first = max(1, recorded - LOCAL_SAMPLE_LIMIT + 1)
    require(len(retired) == recorded - first + 1, ("Incomplete local history", first, recorded, len(retired)))
    for serial, sample in enumerate(retired, first):
        path = sample["path"]
        require(sample["serial"] == serial and type(path) is int and path in range(len(CSV_PATHS)) and
                CSV_PATHS[path] == frames[serial - 1]["renderPath"], ("Mismatched local sample", serial, sample))
        require(valid_ms(sample["gpuMs"]) and valid_ms(sample["recordingMs"]),
                ("Missing local GPU or CPU duration", sample))
    last = retired[-1]
    require(telemetry["recordScope"] == "local" and telemetry["path"] == PATH_NAMES[last["path"]] and
            (telemetry["width"], telemetry["height"]) == (last["width"], last["height"]),
            "Last retired local sample does not match the active graph")
    for key, field in (("gpuLocal", "gpuMs"), ("cpuRecord", "recordingMs")):
        require(math.isclose(telemetry["live"][key]["current"], last[field], rel_tol=1e-6, abs_tol=1e-6),
                ("Local read and workbench durations differ", key, last))
    return dict(recorded=recorded, retained=len(retired), firstSerial=first, lastSerial=last["serial"])


def check_profile(out, runtime, receipt, timed):
    telemetry = runtime["renderTelemetry"]
    shutdown = receipt["shutdown"]
    report = read(out / "timing.json")
    with (out / "timing.csv").open(encoding="utf-8", newline="") as stream:
        frames = list(csv.DictReader(stream))
    # The trace number counts successful reads. The CSV contains the submitted frame number.
    require(len(frames) == shutdown["rendered"] == report["samples"] == report["submission"]["frames"],
            ("GPU timing count mismatch", len(frames), shutdown, report["samples"], report["submission"]["frames"]))
    for index, frame in enumerate(frames, 1):
        require(int(frame["frame"]) == index and valid_ms(float(frame["frameMs"])), ("Invalid frame", index, frame))
    require(math.isclose(float(frames[-1]["frameMs"]), telemetry["live"]["gpuFrame"]["current"],
                         rel_tol=1e-6, abs_tol=1e-6), "Last CLI frame does not match live telemetry")
    totals = Counter()
    count = 0
    with (out / "timing.passes.jsonl").open(encoding="utf-8") as stream:
        for count, line in enumerate(stream, 1):
            row = json.loads(line)
            require(row["frame"] == count and 0 < len(row["passes"]) <= TIMED_PASS_LIMIT,
                    ("Invalid pass trace", count, row))
            for item in row["passes"]:
                require(item["available"] and valid_ms(item["milliseconds"]), ("Missing pass timing", count, item))
                if item["name"] in totals or len(totals) < AGGREGATE_NAME_LIMIT:
                    totals[item["name"]] += 1
    require(count == len(frames), ("Missing pass trace rows", count, len(frames)))
    require({p["name"]: p["samples"] for p in report["gpuPassTimings"]} == totals,
            "Aggregated pass counts differ from the trace")
    names = [telemetry["graph"]["passes"][i]["name"] for i in timed]
    require(names == [p["name"] for p in row["passes"]], "CLI and graph order differ")
    for i, p in zip(timed, row["passes"]):
        require(math.isclose(p["milliseconds"], telemetry["passMs"][i], rel_tol=1e-6, abs_tol=1e-6),
                ("Different timestamps for the same submission", p))
    shutdown["cliSamples"] = count
    if receipt["study"]:
        shutdown["local"] = check_local_profile(runtime["nprStudy"], telemetry, frames)


class WorkbenchClient:
    def __init__(self, args, endpoint, token, receipt, deadline):
        self.out = args.output
        self.endpoint = endpoint
        self.token = token
        self.receipt = receipt
        self.deadline = deadline
        self.sequence = 0

    def call(self, op, **fields):
        from validation_endpoint import exchange

        remaining = self.deadline - time.monotonic()
        require(remaining > 1, "Editor check reached its time limit")
        self.sequence += 1
        # A cold first draw under synchronization validation can exceed 30 s.
        # The protocol caps each request at 60 s, including this startup wait.
        limit = 60000 if self.sequence == 1 and op == "wait-frames" else 30000
        request = dict(op=op, timeoutMs=min(limit, int(remaining * 1000)), **fields)
        result = exchange(self.endpoint, self.token, request)
        if op in ("edit", "input", "screenshot"):
            self.receipt["actions"].append(dict(**request, passed=result["passed"]))
        require(result["passed"], (request, result))
        return result.get("value")

    def edit(self, command, **parameters):
        version = json.loads(self.query("document.version"))
        return self.call("edit", commandId=command, parameters=parameters,
                         requestId=f"workbench-{self.sequence}", baseVersion=version)["value"]

    def query(self, name):
        return self.call("query", name=name)

    def frames(self, count=6):
        self.call("wait-frames", frames=count)

    def workspace(self):
        ws = json.loads(self.query("editor.workspace"))
        require(not ws["uiErrors"], ws["uiErrors"])
        return ws

    def input(self, action, **fields):
        self.call("input", domain="editor", event=dict(action=action, **fields))
        self.frames(5 if action == "click" else 3)

    def click(self, target, **fields):
        self.input("click", target=target, **fields)

    def capture(self, label, *, keep_hover=False, allow_flat=False):
        from PIL import Image

        # Move hover hints off the framebuffer before comparing viewport pixels.
        if not keep_hover:
            self.input("mouse", target="viewport.image", down=False, offset=[-9000, -9000])
        ws = self.workspace()
        write_json(self.out / f"{label}-workspace.json", ws)
        count = self.query("engine.screenshots")
        self.call("screenshot", label=label)
        self.frames(4)
        require(self.query("engine.screenshots") == count + 1, f"Missing capture {label}")
        path = self.out / "captures" / f"{label}.png"
        rect = ws["image"]
        x, y, w, h = (round(rect[key]) for key in ("x", "y", "width", "height"))
        with Image.open(path) as image:
            require(x >= 0 and y >= 0 and w > 4 and h > 4 and x+w <= image.width and y+h <= image.height,
                    (rect, image.size))
            view = image.crop((x, y, x + w, y + h)).convert("RGB")
        require(allow_flat or any(lo != hi for lo, hi in view.getextrema()), f"Empty viewport {label}")
        self.receipt["captures"][label] = dict(image=rect, sha256=digest(path))
        return view


@contextmanager
def editor(args, receipt, deadline):
    from run_playable_long_run import NativeWindow
    from validation_endpoint import wait_for_endpoint

    out = args.output
    token = secrets.token_hex(32)
    env = dict(os.environ, AZURE_WORKBENCH_TOKEN=token, AZURERENDER_RESOURCE_ROOT=str(out),
               AZURERENDER_EDITOR_CONFIG=str(out / "config"), AZURERENDER_EDITOR_DPI=str(args.dpi),
               VK_LOADER_LAYERS_DISABLE="~implicit~")
    for key in ("AZURERENDER_EDITOR_UI_ACTIONS", "AZURERENDER_UI_OBSERVATION", "AZURERENDER_EDITOR_WORKSPACE",
                "VK_INSTANCE_LAYERS", "VK_LAYER_SETTINGS_PATH"):
        env.pop(key, None)
    if args.validation:
        env.update(VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LAYER_SETTINGS_PATH=str(out))
        (out / "vk_layer_settings.txt").write_text(
            "khronos_validation.validate_sync = true\n"
            "khronos_validation.debug_action = VK_DBG_LAYER_ACTION_LOG_MSG\n"
            f"khronos_validation.log_filename = {(out / 'validation.log').as_posix()}\n"
            "khronos_validation.report_flags = error,warn,info\n", encoding="utf-8")
    command = [str(args.exe), "--editor-project", str(args.project), "--editor-close-policy", "discard",
               "--width", str(args.width), "--height", str(args.height), "--fixed-frame-step",
               "--validation-token-env", "AZURE_WORKBENCH_TOKEN", "--validation-endpoint", str(out / "endpoint.json"),
               "--runtime-report", str(out / "runtime.json")]
    if args.english:
        command += ["--set", "editor.language=1"]
    # Keep packaged checks on the same startup and cache path as both launchers.
    if args.mode == "study" or (args.exe.parent.parent / "workbench-manifest.json").is_file():
        env.update(AZURERENDER_PIPELINE_CHECKPOINTS="1", AZURERENDER_PARALLEL_SCENE_PREPARATION="1",
                   AZURERENDER_PARALLEL_MATERIAL_PIPELINES="1")
    if args.mode == "study":
        command += ["--set", "editor.scale=0.82"]
        if not args.profile:
            command.append("--gpu-timing")
    if args.profile:
        command += ["--gpu-timing", "--gpu-pass-timing", "--gpu-timing-output", str(out / "timing.json")]
    receipt.update(command=command, editorSha256=digest(args.exe), validation=args.validation, dpi=args.dpi)
    write_json(out / "run.json", receipt)
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    with (out / "editor.log").open("wb") as log:
        launched = time.monotonic()
        process = subprocess.Popen(command, cwd=out, env=env, startupinfo=startup,
                                   stdout=log, stderr=subprocess.STDOUT)
        receipt["pid"] = process.pid
        try:
            # Building the initial pipeline set with synchronization validation
            # can consume most of a batch. Keep the shutdown allowance intact.
            endpoint = wait_for_endpoint(out / "endpoint.json", process, max(1, deadline - time.monotonic() - 10))
            receipt["endpointSeconds"] = round(time.monotonic() - launched, 3)
            require(endpoint.get("schemaVersion") == 1 and endpoint.get("address") == "127.0.0.1"
                    and 0 < endpoint.get("port", 0) <= 65535, "Expected a loopback validation endpoint")
            client = WorkbenchClient(args, endpoint, token, receipt, deadline - 10)
            client.frames()
            ready = time.monotonic()
            receipt["firstFramesSeconds"] = round(ready - launched, 3)
            try:
                yield client
            finally:
                receipt["interactionSeconds"] = round(time.monotonic() - ready, 3)
        finally:
            receipt["beforeShutdownSeconds"] = round(time.monotonic() - launched, 3)
            try:
                if process.poll() is None:
                    # The project name prefixes Studio titles. Frozen editors
                    # retain the AzureRender prefix. Always match our own PID.
                    window = NativeWindow(process.pid, ("AzureRender", read(args.project)["name"] + " - "))
                    if window.find():
                        window.close()
                        try:
                            process.wait(timeout=max(1, min(25, deadline - time.monotonic())))
                        except subprocess.TimeoutExpired:
                            receipt["shutdownTimeout"] = True
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=4)
                receipt["exitCode"] = process.returncode
    require(process.returncode == 0, f"Editor exited with {process.returncode}")
    require(digest(args.exe) == receipt["editorSha256"], "Editor changed during test")
    log = (out / "editor.log").read_text(encoding="utf-8", errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log, "Missing clean allocator shutdown")
    if args.validation:
        validation = (out / "validation.log").read_text(encoding="utf-8", errors="replace")
        require("VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in validation,
                "Missing synchronization validation")
        log += validation
    for marker in ("Validation Error", "Validation Warning", "VUID-", "[imgui-error]"):
        require(marker not in log, f"{marker} in editor or validation log")
    runtime = read(out / "runtime.json")
    workspace = runtime["editorWorkspace"]
    require(not workspace["uiErrors"], workspace["uiErrors"])
    rendered = int(re.search(r"Rendered frames: (\d+)", log).group(1))
    telemetry = runtime["renderTelemetry"]
    receipt["shutdown"] = dict(rendered=rendered, published=telemetry["submission"],
                               samples=telemetry["live"]["gpuFrame"]["samples"])
    require(telemetry["submission"] == rendered > 0, ("Unretired frames", receipt["shutdown"]))
    timed = check_pass_timings(telemetry)
    if args.profile:
        check_profile(out, runtime, receipt, timed)
