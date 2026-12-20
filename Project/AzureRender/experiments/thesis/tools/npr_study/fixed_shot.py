"""Freeze a desktop pilot and collect independent, fixed-shot editor runs.

Use the shared engine queue once per block. All output paths are exclusive.
"""
import argparse
from datetime import datetime, timezone
import itertools
import math
import os
from pathlib import Path
import random
import subprocess
import sys

from audit import PATHS, check, read, timing_summary
from evidence import HERE, PROJECT, save, sha, timing
from run import preview, scene

EDITOR = PROJECT.parents[1]/"dist/npr-study-editor/AzureRender.exe"
REVIEW = HERE.parents[1]/"evidence/2026-12-20-npr-editor/review.json"
WARMUP, SAMPLE, TAIL = 300, 1000, 2
START = 5 + WARMUP
FRAMES = START - 1 + SAMPLE + TAIL
SEED = 20261220
RUN_KEYS = ("editorSha256", "bundleSha256", "inputsSha256", "settingsSha256", "studySha256", "levels")
WORKLOAD = dict(width=1920, height=1080, sceneTriangles=163236, skinnedVertices=134953,
                faceSdfTextures=1, materialClassPipelineCount=12, objectShadowPrepared=True,
                snapshotRasterizationSamples=1, jointCapacity=313, computeSkinningPreparedDispatches=1)


def utc():
    return datetime.now(timezone.utc).isoformat()


def orders():
    # A random order of the complete set in each round keeps each position balanced.
    rng = random.Random(SEED)
    result = []
    for cycle in range(2):
        permutations = list(itertools.permutations(range(3)))
        rng.shuffle(permutations)
        for order in permutations:
            result.append(dict(number=len(result)+1, cycle=cycle+1, sequence=[0, *order, 0]))
    return result


def tools():
    return {p: sha(HERE/p) for p in ("fixed_shot.py", "run.py", "audit.py", "evidence.py")}


def check_inputs(plan, exe):
    expected = plan["identity"]
    root = exe.parent
    check(plan["scripts"] == tools() and plan["reviewSha256"] == sha(REVIEW), "Source or review change")
    check(sha(root/"snapshot.json") == expected["bundleSha256"], "Editor bundle mismatch")
    inventory = read(root/"snapshot.json")["files"]
    check(len(inventory) == expected["files"] and sha(exe) == expected["editorSha256"], "Editor identity")
    for name, digest in inventory.items():
        path = (root/name).resolve(strict=True)
        check(path.is_relative_to(root) and sha(path)==digest, "Bundled file mismatch: "+name)
    docs = {"projectSha256":"project.azureproject", "idleSha256":"assets/idle.json",
            "inputsSha256":"inputs.json", "settingsSha256":"config/engine-settings.json",
            "studySha256":"npr-study.json"}
    for key, name in docs.items():
        check(sha(PROJECT/name)==expected[key], "Project change: "+name)
    for name, digest in expected["levels"].items():
        check(sha(PROJECT/"assets"/name)==digest, "Level change: "+name)
    subprocess.run([sys.executable, "-B", str(PROJECT/"verify.py"), "--local"], check=True)


def protocol():
    return dict(schemaVersion=1, purpose="exploratory-fixed-shot", identity=read(REVIEW)["identity"],
                reviewSha256=sha(REVIEW), scripts=tools(), gpu="NVIDIA GeForce RTX 4060 Laptop GPU",
                driver="595.79", workload=WORKLOAD, paths=PATHS, seed=SEED, blocks=orders(),
                firstStudyFrame=5, warmup=WARMUP, firstSample=START, samples=SAMPLE, tail=TAIL,
                frames=FRAMES, primary="localGpuMeanMs", secondary=["frameGpuMeanMs","cpuRecordingMeanUs"],
                referencePositions=[1,5], driftFlagPercent=10, budgetFraction=0.01, targetHz=60,
                invalidation="stop on failed workload, timing, identity or process check; retain attempts")


def sensor():
    keys = "name,driver_version,temperature.gpu,clocks.gr,clocks.mem,power.draw,utilization.gpu"
    rows = subprocess.check_output(["nvidia-smi", "--query-gpu="+keys, "--format=csv,noheader,nounits"],
                                   text=True, timeout=15).strip().splitlines()
    check(len(rows)==1, "Select the study device explicitly")
    name, driver, temp, core, memory, watts, busy = [x.strip() for x in rows[0].split(",")]
    return dict(utc=utc(), gpu=name, driver=driver, tempC=int(temp), graphicsMHz=int(core),
                memoryMHz=int(memory), watts=float(watts), busyPercent=int(busy))


def verify_trial(trial, plan, path):
    run, report, live = (trial[k] for k in ("run", "report", "live"))
    check(run["status"]=="ran" and run["exitCode"]==0 and not run["uiErrors"] and
          not run["visible"] and run["loader"]=={"VK_LOADER_LAYERS_DISABLE":"~implicit~",
          "VK_LOADER_DRIVERS_SELECT":"*nv-vk64*"}, "Environment or process mismatch")
    check(all(run[k]==plan["identity"][k] for k in RUN_KEYS) and
          run["sourceSha256"]==plan["scripts"]["run.py"], "Trial fingerprint")
    check(run["command"]==["AzureRender.exe", "--editor-project", "project.azureproject",
          "--editor-close-policy", "discard", "--width", "1920", "--height", "1080",
          "--runtime-report", "runtime.json", "--smoke-frames", str(FRAMES), "--gpu-timing",
          "--gpu-timing-output", "timing.json", "--editor-actions", "actions.json"], "Timing command")
    check(all(report[k]==v for k,v in WORKLOAD.items()) and report["gpu"]==plan["gpu"] and
          report["samples"]==FRAMES and report["presentTiming"] is None and not report["gpuPassTimings"],
          "Workload changed")
    check(all(live[k]==v for k,v in dict(active=True, frozen=True, seconds=.7, layer=0, clean=True,
          strength=1, outline=True, dynamicSupported=True, path=path, scene="assets:/03-paths.azurelevel").items()),
          "Shot changed")
    check(trial["actions"]==[scene(2,2), preview(5,path=path)], "Editor action mismatch")
    summary = timing_summary(run, report, live, trial["rows"], trial["actions"])
    check(summary["maxRate"]==120 and summary["vsync"] and summary["presentMode"]=="FIFO", "Pacing change")
    for sample in live["retired"][START-1:]:
        check(sample["path"]==path and all(sample[key] is not None and math.isfinite(sample[key]) and
              sample[key]>0 for key in ("gpuMs","recordingMs")), "Invalid measured query")
    check(len(live["retired"][START-1:])==SAMPLE, "Incomplete sample")
    for key in ("before", "after"):
        check(trial[key]["gpu"]==plan["gpu"] and trial[key]["driver"]==plan["driver"], "Device change")


def collect(exe, folder, plan_file, number):
    plan = read(plan_file)
    check(plan==protocol(), "Run the frozen protocol with its original programs")
    check_inputs(plan, exe)
    spec = plan["blocks"][number-1]
    trials = []
    folder.mkdir(parents=True, exist_ok=False)
    save(folder/"started.json", dict(started=utc(), planSha256=sha(plan_file), spec=spec))
    for position, path in enumerate(spec["sequence"], 1):
        working = folder/f"p{position}"
        env = dict(os.environ, VK_LOADER_DRIVERS_SELECT="*nv-vk64*")
        before = sensor()
        save(folder/f"p{position}-before.json", before)
        subprocess.run([sys.executable, "-B", str(HERE/"run.py"), "pace", "--output", str(working),
                        "--exe", str(exe), "--path", str(path), "--frames", str(FRAMES),
                        "--timeout", "300"], env=env, check=True)
        after = sensor()
        trial = dict(position=position, before=before, after=after, **timing(working))
        trial["run"]["rawSha256"]["timing.csv"] = sha(working/"timing.csv")
        save(folder/f"p{position}.json.gz", trial)
        verify_trial(trial, plan, path)
        trials.append(trial)
        print("Verified", number, position, PATHS[path], flush=True)
    check_inputs(plan, exe)
    save(folder/"block.json.gz", dict(spec=spec, planSha256=sha(plan_file), trials=trials))


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["freeze","collect"])
    parser.add_argument("--plan", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--block", type=int, choices=range(1,13))
    parser.add_argument("--exe", type=Path, default=EDITOR)
    args = parser.parse_args()
    executable = args.exe.resolve(strict=True)
    if args.mode=="freeze":
        new = protocol()
        check_inputs(new, executable)
        save(args.plan, new)
        print("Frozen", sha(args.plan))
    else:
        if not (args.block and args.output):
            parser.error("Use --block and a new --output directory for one entire block")
        collect(executable, args.output, args.plan, args.block)
