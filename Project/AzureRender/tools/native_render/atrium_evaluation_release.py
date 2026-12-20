"""Materialize a standalone, verified local evaluation in the measured managed run."""
import argparse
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

from .atrium_evaluation_entry import check_state, digest, project_mounts, valid_key, validate_files
from .atrium_lighting_profile import read, require
from .atrium_sign_probe import _json
from .atrium_project_closure import restrict

LEVEL = "project/neutral/playable.azurelevel"
GRAPH = "project/content-assets/joint-playable-speed-blend.json"
SCRIPT = "project/content-assets/review-focus.lua"
SOURCE = "c6a1124229df5371a7a539896a2739b6ac568fde0fabd7ab68ef32f9b2ca6e09"
FOCUS = "cf6083d219cacbc40a6ce879bd89846a3728724cd91729efb7a29c8e5bc88621"
ROUTE = "a8411239207f26d636850c0d2cd46d36bbb1c1246409234885c8c8ca6f7e7db7"
PRISM_INPUTS = "9e4fe53a0f248ec2fc91c9e349646cd70f39fe091e5635bf655a8f41d756634b"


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


def verify_route(path):
    timing = read(path / "timing.json")
    runtime = read(path / "runtime.json")
    check_state(runtime, 780)
    rows = runtime["routeFrames"]
    state = hashlib.sha256(json.dumps(rows, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    require(state == ROUTE and runtime["replayedActions"] == 19, "Interactive state changed")
    require((timing["width"], timing["height"], timing["samples"],
             timing["cpuFrame"]["sampleOffsetFrame"]) == (1920, 1080, 780, 0), "Different timing basis")
    with (path / "timing.csv").open(encoding="utf-8", newline="") as source:
        gpu = percentile([float(row["frameMs"]) for row in csv.DictReader(source)])
    cpu = percentile(timing["cpuFrame"]["workSamplesMs"])
    log = (path / "log.txt").read_text(encoding="utf-8", errors="replace")
    cmd = read(path / "cmd.json")
    require("--disable-parallel-recording" in cmd and "runtime.maxFrameRate=60" in cmd
            and not any(k.startswith("--qa-") for k in cmd) and "--gpu-pass-timing" not in cmd
            and "Allocator after unload: buffers=0 images=0" in log and "VUID-" not in log,
            "Unexpected replay mode or incomplete unload")
    require(cpu <= 8. and gpu <= 13.81, "Frame time outside budget")
    return dict(route=state, gpuP95=gpu, cpuP95=cpu, frames=780, chains=15, actions=19,
                evidence={key: digest(path / key) for key in ("cmd.json", "timing.json", "timing.csv",
                                                              "runtime.json", "log.txt")})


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


def validation(run, tag, image):
    """Pin both interactive and still-image inputs before copying resources."""
    leaf(tag)
    leaf(image)
    require(tag.startswith("perfFinal") and "Cached" in tag and image.startswith("beauty"),
            "Expected a timed build and a fixed validation view")
    inputs = read(run / (tag+"-inputs.json"))
    require(inputs["ac"] and inputs == read(run / (image+"-inputs.json")), "Different validation inputs")
    dispatches = []
    for name in (tag, image):
        result = read(run / (name+"-dispatch.txt"))
        require(result["task"] == name and result["state"] == "succeeded" and result["owner"] == "endfield"
                and result["run_seconds"] <= 140, "Invalid GPU receipt")
        dispatches.append(result["id"])
    score = read(run / (image+"-result.json"))
    frames = run / image / "frames"
    require(score["image"] == digest(frames / "frame_000000.png")
            and score["manifest"] == digest(frames / "capture_manifest.json")
            and score["trial"] == inputs and score["dispatch"] == dispatches[1]
            and score["regions"]["frame"]["ssim"] >= .90, "Static eligibility failed")
    mode = measured_environment(inputs, tag, image, [
        (run / name / "log.txt").read_text(encoding="utf-8", errors="replace") for name in (tag, image)])
    return inputs, dict(schemaVersion=1, timed=tag, still=image, dispatch=dispatches,
                        result=digest(run / (image+"-result.json")), validation=verify_route(run / tag),
                        centering=mode)


def inventory(base, run, inputs, tag, lab):
    require(digest(base / "staged.json") == SOURCE, "Different reference project")
    pack = run / leaf(inputs["pack"])
    key = run / "switchSets" / (leaf(inputs["overlay"])+".json")
    require(digest(key) == inputs["signature"] and digest(pack / "manifest.json") == inputs["build"],
            "Changed override or player pack")
    files = {}
    for name, h in read(base / "staged.json").items():
        if name.startswith("project/"):
            files[name] = (base / name, h)
    for name, h in read(pack / "manifest.json").items():
        require(name.startswith(("bin/", "neutral/shaders/", "share/")), "Unexpected player input")
        files[name] = (pack / name, h)
    require(files["bin/AzurePlayer.exe"][1] == inputs["exe"], "Different measured player")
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
    files[SCRIPT] = (lab / SCRIPT, FOCUS)
    require(all(valid_key(k) and (p.resolve().is_relative_to(base) or p.resolve().is_relative_to(run))
                for k, (p, _) in files.items()), "Input outside managed directories")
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


def shortcut(output):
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
$link.Description='Atrium | local evaluation | 1920x1080'
$link.Save()
$check=$shell.CreateShortcut($name)
if($check.TargetPath -ne $target -or $check.Arguments -ne '' -or $check.WorkingDirectory -ne (Split-Path -Parent $target)){throw 'Invalid shortcut'}
"""
    subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script], check=True,
                   env=dict(os.environ, AZURE_EVALUATION_ROOT=str(output)), timeout=15,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    return digest(output / "Atrium.lnk")


def copy_cache(lab, output):
    """Copy matching immutable snapshots privately. Device cache filenames remain untouched."""
    key = Path("project/.azure/cache")
    source = lab / key
    require(source.resolve().is_relative_to(lab), "Unexpected cache link")
    records = {}
    for pattern in ("*/*.azcache", "vulkan/*.azpc"):
        for path in source.glob(pattern):
            require(path.is_file() and path.resolve().is_relative_to(source), "Invalid cache input")
            name = path.relative_to(lab)
            expected = digest(path)
            dest = output / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, dest)
            require(digest(dest) == expected, "Cache changed during copy")
            records[name.as_posix()] = expected
    return records


def assemble(base, run, tag, image, folder, lab_name):
    base, run = base.resolve(strict=True), run.resolve(strict=True)
    require(base.parent == run.parent and base != run and run.parent.name == "runs",
            "Use separate managed baseline and evaluation directories")
    lab = run / leaf(lab_name)
    require(lab.resolve().parent == run, "Unexpected laboratory root")
    output = run / leaf(folder)
    inputs, checked = validation(run, tag, image)
    files = inventory(base, run, inputs, tag, lab)
    output.mkdir(exist_ok=False)
    (output / ".keep").write_text("Local evaluation. Preserve verification and runtime inputs.\n",
                                 encoding="utf-8")
    staged = {}
    for name, (source, expected) in files.items():
        dest = output / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)
        require(digest(dest) == expected, f"Changed resource {name}")
        staged[name] = expected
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
                 manifest=digest(output / "neutral/launch-files.json"), shortcut=shortcut(output),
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
    args = parser.parse_args()
    print(assemble(args.baseline, args.run, args.timed, args.still, args.folder, args.lab))
