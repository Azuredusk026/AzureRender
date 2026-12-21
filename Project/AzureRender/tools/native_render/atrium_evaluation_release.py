"""Materialize a standalone local evaluation or formal package in a managed run."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from .atrium_evaluation_entry import check_state, digest, measured_switches, project_mounts, valid_key, validate_files
from .atrium_lighting_profile import read, require
from .atrium_sign_probe import _json
from .atrium_project_closure import restrict

LEVEL = "project/neutral/playable.azurelevel"
GRAPH = "project/content-assets/joint-playable-speed-blend.json"
SCRIPT = "project/content-assets/review-focus.lua"
SOURCE = "c6a1124229df5371a7a539896a2739b6ac568fde0fabd7ab68ef32f9b2ca6e09"
FOCUS = "cf6083d219cacbc40a6ce879bd89846a3728724cd91729efb7a29c8e5bc88621"
ROUTE = "a8411239207f26d636850c0d2cd46d36bbb1c1246409234885c8c8ca6f7e7db7"
ACTOR = "project/content-character/hero-idle-opaque-overlays.glb"
RISE_GRAPH = "e96fa6693a2ef22807a4281b8b7ff3f1626b33207a83d0f105f7116e48c00481"
RISE_MODEL = "c7f68749ee73332e6415993a7bf80b81c31205b7235a149f0b2fea36ebf96820"
RISE_ROUTE = "a605de1ad64bf502f9532b1ba2d50fe6ab4c201b09bfe8d9264b546912c7b54c"
TURN_GRAPH = "409ca98b379075e185bf81754702a692cfce60b51196c497a224d1cc1054fe31"
TURN_MODEL = "39d6e0ebe092faed0e215f4f71d8a9a3235984f2ebbf4e44f9bb043952ee7cd5"
TURN_SCRIPT = "23bd76a126c32e0c300f79495a0343eea62ae08ab878d1c1683d61eb06b98a25"
TURN_ROUTE = "78e8c999bdfcd99bd7e83f5cf56c5c61b007341e9597f3e6b25c5ba2f0c2e5e5"
BLINK_GRAPH = "7515726e40dd581cfd49ba3719b8692ce312b5b15dbb1acaaece4db88491f1ad"
BLINK_MODEL = "9a238047e24acc055d5e8f5d753bfb7c78e838d7df05690067e260c9b1288d54"
BLINK_SCRIPT = "0e22def52246319d88b4f827cf1645b8ddae577e4e348c9f5968c81f110a299e"
PRISM_INPUTS = "9e4fe53a0f248ec2fc91c9e349646cd70f39fe091e5635bf655a8f41d756634b"
FORMAL_REFERENCE = "af67600fcbb25060f1770a4bedb5e13b64a981229c9b24d9db29492db1fb5e18"
FORMAL_REGIONS = ("canopy", "glass", "reflect")


def leaf(name):
    require(re.fullmatch(r"[A-Za-z0-9_-]{1,100}", name) is not None, "Invalid run identifier")
    return name


def percentile(series):
    require(len(series) == 780 and all(type(v) in (float, int) and math.isfinite(v) and v >= 0
                                      for v in series), "Incomplete frame times")
    return sorted(series[300:])[455]


def gameplay(scene):
    require(len(scene["lights"]) == 18 and all(light["enabled"] for light in scene["lights"]),
            "Invalid light rig")
    components = {item["id"]: item["components"] for item in scene["nodes"]}
    require(len(components) == len(scene["nodes"]), "Duplicate scene nodes")
    for kind, count in (("azure.rigid-body", 109), ("azure.animator", 11), ("azure.indirect-light-grid", 1),
                        ("azure.planar-reflector", 1)):
        require(sum(kind in item for item in components.values()) == count, f"Invalid {kind} count")
    require("azure.third-person-camera" in components["camera"]
            and not components["camera"]["azure.camera"]["data"]["enabled"]
            and components["hero"]["azure.script"]["data"]["asset"] == "assets:/review-focus.lua"
            and "azure.indirect-light-blocker" in components["hero"]
            and scene["renderSettings"].get("sourceJitterPixels", [0, 0]) == [0, 0],
            "Expected interactive motion, view and lighting")


def motion_profile(inputs):
    """Bind each opt-in graph to its measured controller, model and full route."""
    graph = inputs["graph"]
    if graph == BLINK_GRAPH:
        require(inputs.get("script") == BLINK_SCRIPT, "Blink layer requires the measured controller")
        return BLINK_SCRIPT, BLINK_MODEL, TURN_ROUTE
    if graph == TURN_GRAPH:
        require(inputs.get("script") == TURN_SCRIPT, "Turn layer requires the measured controller")
        return TURN_SCRIPT, TURN_MODEL, TURN_ROUTE
    require(inputs.get("script", FOCUS) == FOCUS, "Unexpected controller for base graph")
    if graph == RISE_GRAPH:
        return FOCUS, RISE_MODEL, RISE_ROUTE
    return FOCUS, None, ROUTE


def verify_timed_command(command):
    """Keep replay screenshots and scripted validation outside clean timing runs."""
    require(isinstance(command, list) and all(isinstance(arg, str) for arg in command),
            "Invalid replay command")
    excluded = {"--gpu-pass-timing", "--capture-dir", "--capture-frames", "--screenshot"}
    for arg in command:
        key = arg.partition("=")[0]
        require(not key.startswith(("--qa-", "--validation-")) and key not in excluded,
                "Capture or validation work in timing replay")
    for key, value in (("--capture-fps", "60"), ("--smoke-frames", "780")):
        selections = [command[i + 1] if i + 1 < len(command) else None
                      for i, arg in enumerate(command) if arg == key]
        require(selections == [value] and not any(arg.startswith(key+"=") for arg in command),
                "Different replay clock or length")
    require("--fixed-frame-step" in command and "--disable-parallel-recording" in command
            and "runtime.maxFrameRate=60" in command, "Different replay mode")


def verify_route(path, inputs=None, formal=False):
    timing = read(path / "timing.json")
    runtime = read(path / "runtime.json")
    check_state(runtime, 780)
    rows = runtime["routeFrames"]
    state = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    expected = ROUTE if inputs is None else motion_profile(inputs)[2]
    require(state == expected and runtime["replayedActions"] == 19, "Interactive state changed")
    require((timing["width"], timing["height"], timing["samples"],
             timing["cpuFrame"]["sampleOffsetFrame"]) == (1920, 1080, 780, 0), "Different timing basis")
    with (path / "timing.csv").open(encoding="utf-8", newline="") as source:
        samples = list(csv.DictReader(source))
        if formal:
            require([row.get("frame") for row in samples] == [str(n) for n in range(1, 781)],
                    "Missing or reordered GPU frames")
        gpu = percentile([float(row["frameMs"]) for row in samples])
    cpu = percentile(timing["cpuFrame"]["workSamplesMs"])
    log = (path / "log.txt").read_text(encoding="utf-8", errors="replace")
    verify_timed_command(read(path / "cmd.json"))
    require("Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log,
            "Incomplete unload or graphics validation error")
    require(cpu <= 8. and gpu <= 13.81, "Frame time outside budget")
    receipt = dict(route=state, gpuP95=gpu, cpuP95=cpu, frames=780, chains=15, actions=19,
                   evidence={key: digest(path / key) for key in ("cmd.json", "timing.json", "timing.csv",
                                                                 "runtime.json", "log.txt")})
    if formal:
        tracks = sorted(actor["node"] for actor in rows[0]["animations"]
                        if actor["node"].startswith("moving-logistics-"))
        require(len(tracks) == len(set(tracks)) == 10, "Invalid logistics tracks")
        require(all(sorted(actor["node"] for actor in row["animations"]
                           if actor["node"].startswith("moving-logistics-")) == tracks for row in rows),
                "Incomplete logistics motion")
        clocks = {key: set() for key in tracks}
        for row in rows:
            for actor in row["animations"]:
                if actor["node"] in clocks:
                    instant = actor.get("time")
                    require(type(instant) in (int, float) and math.isfinite(instant), "Invalid logistics clock")
                    clocks[actor["node"]].add(instant)
        require(all(len(values) > 1 for values in clocks.values()), "Stationary logistics track")
        receipt["logisticsTracks"] = tracks
    return receipt


def measured_environment(inputs, tag, image, logs):
    def mode(name):
        return "quadratic" if "Quadratic" in name else "1" if "Center" in name else "0"
    require(mode(tag) == mode(image), "Different temporal settings")
    reserve = inputs.get("capacity", 0)
    require(type(reserve) is int and 0 <= reserve <= 16384, "Invalid material reserve")
    for log in logs:
        records = [int(m) for m in re.findall(r"Indexed material capacity: (\d+)\s*$", log, re.MULTILINE)]
        require(records == ([reserve] if reserve else []), "Material reserve differs from the captured run")
        require("Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log,
                "Incomplete capture or validation error")
    return mode(tag)


def validate_switches(inputs, command):
    overrides = measured_switches(inputs)[1]
    selected = [command[i + 1] if i + 1 < len(command) else None
                for i, arg in enumerate(command) if arg == "--set"]
    require(selected == ["runtime.maxFrameRate=60", *overrides]
            and not any(arg.startswith("--set=") for arg in command), "Unmeasured launch settings")


def validate_power(inputs, process, require_final=False):
    """Require the recorded power state at both ends of new captures."""
    require(inputs.get("ac") is True, "Capture started on battery")
    if require_final or process.exists() or inputs.get("graph") == BLINK_GRAPH or any(measured_switches(inputs)):
        require(process.is_file(), "Missing final power state")
        flags = [s.strip() for s in process.read_text(encoding="utf-8", errors="replace").splitlines()
                 if s.strip().startswith("end AC ")]
        require(flags == ["end AC True"], "Unstable power during capture")


def quality_gate(score, formal=False):
    regions = score["regions"]
    ssim = regions["frame"]["ssim"]
    require(type(ssim) in (float, int) and (.95 if formal else .90) <= ssim <= 1,
            "Static eligibility failed")
    if not formal:
        return None
    require(score.get("source") == FORMAL_REFERENCE, "Different formal image reference")
    luma = {}
    for name in FORMAL_REGIONS:
        value = regions.get(name, {}).get("luma")
        require(type(value) in (float, int) and math.isfinite(value) and abs(value) <= .10,
                f"Formal brightness budget exceeded: {name}")
        luma[name] = value
    return dict(reference=FORMAL_REFERENCE, ssim=ssim, luma=luma)


def managed_sibling(run, path):
    root = path.resolve(strict=True)
    require(root == path.absolute() and root.is_dir() and root.parent == run.parent
            and run.parent.name == "runs", "Use a direct managed sibling run")
    leaf(root.name)
    return root


def measured_pack(run, inputs, pack_root=None):
    """Resolve a player pack inside the evaluation run or an explicit sibling run."""
    run = run.resolve(strict=True)
    root = run if pack_root is None else managed_sibling(run, pack_root)
    pack = root / leaf(inputs["pack"])
    require(pack.resolve(strict=True) == pack and pack.is_dir(), "Unexpected player pack path")
    return pack


def pack_inventory(pack, inputs):
    manifest = pack / "manifest.json"
    require(manifest.resolve(strict=True).parent == pack and digest(manifest) == inputs["build"],
            "Changed player pack")
    records = read(manifest)
    require(isinstance(records, dict) and len({name.casefold() for name in records}) == len(records),
            "Ambiguous player pack files")
    require("bin/AzurePlayer.exe" in records and records["bin/AzurePlayer.exe"] == inputs["exe"],
            "Different measured player")
    files = {}
    for name, h in records.items():
        require(valid_key(name) and name.startswith(("bin/", "neutral/shaders/", "share/"))
                and isinstance(h, str) and re.fullmatch("[a-f0-9]{64}", h),
                "Unexpected player input")
        path = pack / name
        require(path.resolve(strict=True).is_relative_to(pack) and path.is_file(), "Player input outside pack")
        files[name] = (path, h)
    require(digest(files["bin/AzurePlayer.exe"][0]) == inputs["exe"], "Different measured player")
    return files


def validate_pack_command(command, pack, project=None):
    require(isinstance(command, list) and command and all(isinstance(arg, str) for arg in command),
            "Invalid measurement command")
    require(Path(command[0]).resolve(strict=True) == pack / "bin/AzurePlayer.exe", "Different replay player")
    paths = {"--resource-root": pack / "neutral"}
    if project is not None:
        paths["--project"] = project
    for key, path in paths.items():
        selected = [command[i + 1] if i + 1 < len(command) else None
                    for i, arg in enumerate(command) if arg == key]
        require(len(selected) == 1 and selected[0] is not None and not any(arg.startswith(key+"=") for arg in command)
                and Path(selected[0]).resolve(strict=True) == path, f"Different replay path: {key}")


def validate_frame_command(command, still):
    """Pin the fixed QA view and the uninstrumented interactive replay separately."""
    expected = {"--capture-fps": "60", "--width": "2560" if still else "1920",
                "--height": "1440" if still else "1080"}
    if still:
        expected.update({"--qa-camera": "scene", "--qa-light": "scene", "--capture-frames": "1"})
    require(all(command.count(flag) == 1 for flag in ("--headless", "--fixed-frame-step",
                                                     "--disable-parallel-recording")), "Different formal mode")
    for key, value in expected.items():
        found = [command[i+1] if i+1 < len(command) else None
                 for i, part in enumerate(command) if part == key or part.startswith(key+"=")]
        require(found == [value] and key in command, "Different formal command: " + key)


def validation(run, tag, image, formal=False, pack_root=None):
    """Pin both interactive and still-image inputs before copying resources."""
    leaf(tag)
    leaf(image)
    require(tag.startswith("perfFinal") and "Cached" in tag and image.startswith("beauty"),
            "Expected a timed build and a fixed validation view")
    inputs = read(run / (tag+"-inputs.json"))
    require(inputs["ac"] and inputs == read(run / (image+"-inputs.json")), "Different validation inputs")
    measured_switches(inputs)
    pack = measured_pack(run, inputs, pack_root) if formal or pack_root is not None else None
    if pack is not None:
        pack_inventory(pack, inputs)
    project = run.resolve() / leaf(inputs["lab"]) / "project/neutral.azureproject" if formal else None
    dispatches = []
    for name in (tag, image):
        validate_power(inputs, run / (name+"-process.log"), require_final=formal)
        command = read(run / name / "cmd.json")
        validate_switches(inputs, command)
        if pack is not None:
            validate_pack_command(command, pack, project)
        if formal:
            validate_frame_command(command, name == image)
        result = read(run / (name+"-dispatch.txt"))
        require(result["task"] == name and result["state"] == "succeeded" and result["owner"] == "endfield"
                and result["run_seconds"] <= 140, "Invalid GPU receipt")
        if formal:
            require(result.get("kind") == "gpu" and result.get("exit_code") == 0
                    and type(result["id"]) is int and result["id"] > 0 and result["run_seconds"] >= 0,
                    "Invalid formal GPU receipt")
        dispatches.append(result["id"])
    if formal:
        require(len(set(dispatches)) == 2, "Expected separate measurement receipts")
    score = read(run / (image+"-result.json"))
    frames = run / image / "frames"
    require(score["image"] == digest(frames / "frame_000000.png")
            and score["manifest"] == digest(frames / "capture_manifest.json")
            and score["trial"] == inputs and score["dispatch"] == dispatches[1], "Static eligibility failed")
    quality = quality_gate(score, formal)
    if formal:
        capture = read(frames / "capture_manifest.json")
        require((capture["width"], capture["height"], capture["capturedFrames"], capture["qaCamera"],
                 capture["qaLight"], capture["qaIsolation"], capture["viewFogMatch"])
                == (2560, 1440, 1, "scene", "scene", "beauty", "matched"), "Different formal fixed view")
    mode = measured_environment(inputs, tag, image, [
        (run / name / "log.txt").read_text(encoding="utf-8", errors="replace") for name in (tag, image)])
    checked = dict(schemaVersion=1, timed=tag, still=image, dispatch=dispatches,
                   result=digest(run / (image+"-result.json")), validation=verify_route(run / tag, inputs, formal),
                   centering=mode)
    if pack is not None:
        checked["packRun"] = pack.parent.name
    if formal:
        checked.update(mode="formal", quality=quality)
    return inputs, checked


def controller_file(run, tag, lab, controller):
    # A blink capture restores the turn controller on exit. Its archived
    # script, not the next run's working copy, belongs to the measured graph.
    path = run / (leaf(tag)+"-input.lua") if controller == BLINK_SCRIPT else lab / SCRIPT
    require(path.resolve().is_relative_to(run.resolve()) and digest(path) == controller, "Changed controller")
    return path


def inventory(base, run, inputs, tag, lab, pack_root=None):
    require(digest(base / "staged.json") == SOURCE, "Different reference project")
    pack = measured_pack(run, inputs, pack_root)
    key = run / "switchSets" / (leaf(inputs["overlay"])+".json")
    require(digest(key) == inputs["signature"], "Changed override")
    files = {}
    for name, h in read(base / "staged.json").items():
        if name.startswith("project/"):
            files[name] = (base / name, h)
    player_files = pack_inventory(pack, inputs)
    files.update(player_files)
    for name, item in read(key).items():
        require(name.startswith("project/") and name in files and files[name][1] == item["source"]
                and re.fullmatch("[a-f0-9]{64}", item["digest"]), "Unexpected overlay")
        files[name] = (run / "switchFiles" / item["digest"], item["digest"])
    extra = inputs.get("extras", PRISM_INPUTS if inputs["pack"] == "prism" else None)
    require(digest(lab / "extras.json") == extra, "Extra assets do not belong to this validation run")
    for name, h in read(lab / "extras.json").items():
        require(name.startswith("project/assets/") and name not in files, "Invalid extra asset")
        files[name] = (lab / name, h)
    files[LEVEL] = (run / (leaf(inputs["source"])+".json"), inputs["level"])
    files[GRAPH] = (run / (leaf(tag)+"-graph.json"), inputs["graph"])
    controller, model, _ = motion_profile(inputs)
    if model is not None:
        require(ACTOR in files and files[ACTOR][1] == model, "Character differs from the verified motion profile")
    files[SCRIPT] = (controller_file(run, tag, lab, controller), controller)
    require(all(valid_key(k) and (p.resolve().is_relative_to(base) or p.resolve().is_relative_to(run)
                                 or (k in player_files and player_files[k] == (p, h)))
                for k, (p, h) in files.items()), "Input outside managed directories")
    gameplay(read(files[LEVEL][0]))
    if "closure" in inputs:
        pinned = set(read(key)) | set(read(lab / "extras.json")) | {SCRIPT, GRAPH, LEVEL}
        return restrict(files, lab, inputs["closure"], pinned)
    return files


def command_file(python):
    exe = str(python.resolve(strict=True))
    require(python.name.casefold() == "python.exe" and not any(c in exe for c in '%!"\r\n')
            and exe.isascii(), "Use the project Python interpreter")
    return (f'@echo off\r\nsetlocal DisableDelayedExpansion\r\ncd /d "%~dp0"\r\n'
            f'"{exe}" -B "%~dp0launch.py" %*\r\nexit /b %errorlevel%\r\n').encode("ascii")


def shortcut(output, formal=False):
    script = r"""
$ErrorActionPreference='Stop'
$root=$env:AZURE_EVALUATION_ROOT
$name=Join-Path $root 'Atrium.lnk'
if(Test-Path -LiteralPath $name){throw 'Shortcut exists'}
$target=Join-Path $root 'neutral\Launch-Atrium.cmd'
$shell=New-Object -ComObject WScript.Shell
$link=$shell.CreateShortcut($name)
$link.TargetPath=$target
$link.WorkingDirectory=Split-Path -Parent $target
$link.IconLocation=(Join-Path $root 'bin\AzurePlayer.exe')+',0'
$link.Description=$env:AZURE_EVALUATION_DESCRIPTION
$link.Save()
$check=$shell.CreateShortcut($name)
if($check.TargetPath -ne $target -or $check.Arguments -ne '' -or $check.WorkingDirectory -ne (Split-Path -Parent $target)){throw 'Invalid shortcut'}
"""
    label = "local release" if formal else "local evaluation"
    subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script], check=True,
                   env=dict(os.environ, AZURE_EVALUATION_ROOT=str(output),
                            AZURE_EVALUATION_DESCRIPTION=f"Atrium | {label} | 1920x1080"), timeout=15,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    return digest(output / "Atrium.lnk")


def copy_private(files, output):
    """Copy independent files into an empty tree and retain input order."""
    root = output.resolve(strict=True)
    require(all(valid_key(key) for key in files)
            and len({key.casefold() for key in files}) == len(files),
            "Invalid or ambiguous payload name")
    # Resolve complete parents before starting workers. Concurrent creation of
    # a missing ancestor can give Windows an inconsistent canonical path.
    parents = {Path(key).parent for key in files}
    for relative in sorted(parents):
        directory = root / relative
        require(directory.resolve().is_relative_to(root), "Unexpected payload directory")
        directory.mkdir(parents=True, exist_ok=True)
        require(directory.resolve(strict=True) == directory, "Redirected payload directory")

    def transfer(item):
        name, (source, expected) = item
        dest = root / name
        if expected is None:
            expected = digest(source)
        with source.open("rb") as src, dest.open("xb") as out:
            shutil.copyfileobj(src, out, length=1024 * 1024)
        require(digest(dest) == expected, f"Changed resource {name}")
        return name, expected

    with ThreadPoolExecutor(max_workers=4) as pool:
        return dict(pool.map(transfer, files.items()))


def copy_cache(lab, output):
    """Copy matching immutable snapshots privately. Device cache filenames remain untouched."""
    key = Path("project/.azure/cache")
    source = lab / key
    require(source.resolve().is_relative_to(lab), "Unexpected cache link")
    records = {}
    for pattern in ("*/*.azcache", "vulkan/*.azpc"):
        for path in source.glob(pattern):
            require(path.is_file() and path.resolve().is_relative_to(source), "Invalid cache input")
            records[path.relative_to(lab).as_posix()] = (path, None)
    return copy_private(records, output)


def destination(base, run, pack_root, output_run, folder):
    """Keep an independent delivery out of the baseline, player and measurement runs."""
    if output_run is None:
        return run / leaf(folder)
    target = managed_sibling(run, output_run)
    require(target not in (base, run) and (pack_root is None or target != pack_root.resolve(strict=True)),
            "Input runs cannot be used as a separate destination")
    budget = target / "budget.json"
    require(budget.is_file() and budget.resolve(strict=True) == budget and read(budget).get("allowed") is True,
            "Missing destination budget")
    return target / leaf(folder)


def assemble(base, run, tag, image, folder, lab_name, pack_root=None, formal=False, output_run=None):
    base, run = base.resolve(strict=True), run.resolve(strict=True)
    require(base.parent == run.parent and base != run and run.parent.name == "runs",
            "Use separate managed baseline and evaluation directories")
    lab = run / leaf(lab_name)
    require(lab.resolve().parent == run, "Unexpected laboratory root")
    output = destination(base, run, pack_root, output_run, folder)
    marker = (output.parent if output_run is not None else output) / ".keep"
    require(not marker.exists(), "Destination already holds a protected package")
    inputs, checked = validation(run, tag, image, formal=formal, pack_root=pack_root)
    if formal:
        require(inputs["lab"] == lab_name, "Different measured project lab")
    files = inventory(base, run, inputs, tag, lab, pack_root=pack_root)
    if formal:
        scene = read(files[LEVEL][0])
        tracks = sorted(node["id"] for node in scene["nodes"] if node["id"].startswith("moving-logistics-")
                        and "azure.animator" in node["components"] and "azure.renderable" in node["components"])
        require(tracks == checked["validation"]["logisticsTracks"], "Logistics scene differs from replay")
    output.mkdir(exist_ok=False)
    label = "正式交付" if formal else "独立评估"
    with marker.open("x", encoding="utf-8") as stream:
        stream.write(f"中庭{label} {output.name}。入口、校验和回退用途全部解除后复核。\n")
    staged = copy_private(files, output)
    project_mounts(output, create=True)
    (output / "staged.json").write_bytes(_json(staged))
    checked["inputs"] = inputs
    checked["staged"] = digest(output / "staged.json")
    entry = Path(__file__).with_name("atrium_evaluation_entry.py")
    for name, data in (("neutral/evaluation.json", _json(checked)), ("neutral/launch.py", entry.read_bytes()),
                       ("neutral/Launch-Atrium.cmd", command_file(Path(sys.executable)))):
        with (output / name).open("xb") as stream:
            stream.write(data)
        staged[name] = digest(output / name)
    manifest = dict(schemaVersion=1, files=staged)
    (output / "neutral/launch-files.json").write_bytes(_json(manifest))
    cache = copy_cache(lab, output)
    (output / "cache-source.json").write_bytes(_json(cache))
    validate_files(output, manifest)
    saved = dict(schemaVersion=1, staged=checked["staged"], files=len(staged), cacheFiles=len(cache),
                 manifest=digest(output / "neutral/launch-files.json"), shortcut=shortcut(output, formal),
                 cache=digest(output / "cache-source.json"), validation=checked)
    (output / "receipt.json").write_bytes(_json(saved))
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("run", type=Path)
    parser.add_argument("timed")
    parser.add_argument("still")
    parser.add_argument("folder")
    parser.add_argument("--lab", default="prismLab")
    parser.add_argument("--pack-root", type=Path, help="Direct managed sibling run containing the measured player pack")
    parser.add_argument("--output-run", type=Path, help="Separate managed run for the self-contained package")
    parser.add_argument("--formal", action="store_true", help="Require formal image and interactive acceptance")
    args = parser.parse_args()
    print(assemble(args.baseline, args.run, args.timed, args.still, args.folder, args.lab,
                   pack_root=args.pack_root, formal=args.formal, output_run=args.output_run))
