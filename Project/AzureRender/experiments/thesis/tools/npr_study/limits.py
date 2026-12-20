"""Repeat the visible six-cycle rehearsal on the bundled editor with two host limits."""
import argparse
from pathlib import Path
import subprocess
import sys

from audit import check, read, timing_summary
from evidence import timing
from fixed_shot import EDITOR, HERE, check_inputs
from switch_trial import FIXED

LIMITS = (120,80,80,120)


def options(number):
    result = ["--width","1600","--height","900","--switch","--cycles","6","--frames","7200",
              "--show","--present-timing"]
    rate = LIMITS[number-1]
    if rate!=120:
        result.extend(("--max-rate",str(rate)))
    return result


def collect(number,destination):
    plan = read(FIXED/"plan.json")
    check_inputs(plan,EDITOR)
    command = [sys.executable,"-B",str(HERE/"run.py"),"pace","--exe",str(EDITOR),
               "--output",str(destination),*options(number)]
    subprocess.run(command,check=True)
    summary = timing_summary(**timing(destination))
    check(summary["visible"] and summary["maxRate"]==LIMITS[number-1] and summary["vsync"] and
          summary["presentMode"]=="FIFO" and len(summary["pathChanges"])==36, "Frame limit or scene differs")
    check_inputs(plan,EDITOR)
    print("Limit",summary["maxRate"],summary["presentation"]["observed"])


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--launch",type=int,choices=range(1,len(LIMITS)+1),required=True)
    parser.add_argument("--output",type=Path,required=True)
    args = parser.parse_args()
    collect(args.launch,args.output)
