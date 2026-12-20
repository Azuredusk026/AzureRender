"""Observe long host intervals with an independent, low-frequency wake-up probe."""
import argparse
import json
import re
from pathlib import Path
from statistics import median
import subprocess
import sys
import time

from audit import audit_pace, check, read

HERE = Path(__file__).resolve().parent


def diagnose(root, samples):
    run = audit_pace(root)
    report = read(root/"timing.json")
    text = (root/"editor.log").read_text(encoding="utf-8", errors="replace")
    markers = [int(s) for s in re.findall(r"\[(\d+)\].*Compatible document reused", text)]
    opened = [a["frame"] for a in read(root/"actions.json") if a["operation"] == "document.open"]
    check(len(opened) == len(markers) >= 3, "Need a wall-time anchor per scene switch")
    elapsed = [0.]
    for delta in report["framePacing"]["presentReturnIntervalsMs"]:
        elapsed.append(elapsed[-1]+delta)
    # Switch logging takes place inside an interval. The last return precedes it.
    offsets = [t - elapsed[i-2] for t, i in zip(markers, opened)]
    anchor = median(offsets)
    # Only claim proximity; the log lacks the phase of the frame and has millisecond precision.
    uncertainty = max(abs(x-anchor) for x in offsets) + max(elapsed[i-1]-elapsed[i-2] for i in opened) + 1
    gaps = [[end-duration, end] for end,duration in samples["longWakeups"] if duration >= 10]
    cpu = report["cpuFrame"]
    stalls = []
    for i, ms in enumerate(report["framePacing"]["presentReturnIntervalsMs"], 2):
        if ms <= 1000/30:
            continue
        start, end = anchor+elapsed[i-2], anchor+elapsed[i-1]
        nearby = [round(b-a, 3) for a,b in gaps if a <= end+uncertainty and b >= start-uncertainty]
        stalls.append(dict(frame=i, intervalMs=ms, waitMs=cpu["waitSamplesMs"][i-1],
                           cpuWorkMs=cpu["workSamplesMs"][i-1], outsideFrameMs=ms-cpu["totalSamplesMs"][i-1],
                           nearestSwitchFrames=min(abs(i-c["frame"]) for c in run["pathChanges"]),
                           nearbyWakeupMs=nearby))
    return dict(anchors=len(markers), offsetRangeMs=max(offsets)-min(offsets),
                toleranceMs=uncertainty, samples=samples["count"], maximumWakeupMs=samples["maximumMs"],
                over10msWakeups=len(gaps), overlappingStalls=sum(bool(v["nearbyWakeupMs"]) for v in stalls),
                stalls=stalls)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--present-timing", action="store_true")
    args = parser.parse_args()
    out = args.output.resolve()
    if out.exists():
        raise FileExistsError(out)
    command = [sys.executable, "-B", str(HERE/"run.py"), "pace", "--show", "--switch", "--frames", "7200",
               "--cycles", "6", "--exe", str(args.exe.resolve(strict=True)), "--output", str(out)]
    if args.present_timing:
        command.append("--present-timing")
    target = subprocess.Popen(command)
    samples = dict(requestMs=2, count=0, maximumMs=0., longWakeups=[])
    last = time.perf_counter_ns()
    while target.poll() is None:
        time.sleep(.002)
        current, utc_ms = time.perf_counter_ns(), time.time_ns()/1e6
        dt, last = (current-last)/1e6, current
        samples["count"] += 1
        samples["maximumMs"] = max(samples["maximumMs"], dt)
        if dt > 5:
            samples["longWakeups"].append([utc_ms, dt])
    if target.returncode:
        raise RuntimeError("Pacing diagnostic failed")
    (out/"probe.json").write_text(json.dumps(samples, indent=2)+"\n", encoding="utf-8")
    result = diagnose(out, samples)
    (out/"stalls.json").write_text(json.dumps(result, indent=2)+"\n", encoding="utf-8")
    print("Long intervals", len(result["stalls"]), "near independent delayed wakeups", result["overlappingStalls"])


if __name__ == "__main__":
    main()
