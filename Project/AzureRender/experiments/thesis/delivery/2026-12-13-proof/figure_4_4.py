"""Render the CPU plot in microseconds using the archived per-run means."""
import csv
from collections import defaultdict
from io import TextIOWrapper
from pathlib import Path
import runpy
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / "2026-12-13/DMT2309242_Evidence.zip"


def draw():
    chart = runpy.run_path(str(HERE.parent / "2026-12-13-edited/figures.py"))
    groups = defaultdict(dict)
    column = "cpuRecordingMs_mean"
    with ZipFile(SOURCE) as archive, archive.open("expected/runs.csv") as records:
        for row in csv.DictReader(TextIOWrapper(records, encoding="utf-8-sig")):
            number, path = int(row["block"]), row["path"]
            if path in groups[number]:
                raise ValueError((number, path))
            groups[number][path] = dict(row, cpu_us=float(row[column]) * 1000)
    if set(groups) != set(range(1, 31)):
        raise ValueError("Expected blocks 1 to 30")
    by_load = defaultdict(list)
    for number, block in sorted(groups.items()):
        keys = {(r["device"], int(r["width"]), r["complexity"]) for r in block.values()}
        if len(keys) != 1 or set(block) != set(chart["PATHS"]):
            raise ValueError(number)
        by_load[keys.pop()].append(block)
    if len(by_load) != 8:
        raise ValueError("Expected eight panels")
    output = HERE / "_local"
    output.mkdir(exist_ok=True)
    chart["plt"].rcParams.update({"font.size": 11, "axes.spines.top": False,
                                 "axes.spines.right": False, "pdf.fonttype": 42,
                                 "axes.titleweight": "semibold"})
    chart["panels"](by_load, output, "04_cpu_recording", "cpu_us",
                    "Mean CPU command recording time (µs)")


if __name__ == "__main__":
    draw()
