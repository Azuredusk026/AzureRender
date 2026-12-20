"""Check time spent pumping an independent Win32 message queue, with no input capture."""
from pathlib import Path
import ctypes as c
from ctypes import wintypes as w
import json
import subprocess
import sys
import argparse

from fixed_shot import EDITOR, HERE
from limits import options
import time

def diagnostic(out,command,round_number):
    counts = 0
    spans = []
    clock = time.perf_counter_ns
    user = c.WinDLL("user32")
    peek = user.PeekMessageW
    peek.argtypes = [c.POINTER(w.MSG),w.HWND,w.UINT,w.UINT,w.UINT]
    msg = w.MSG()
    peek(c.byref(msg),None,0,0,0)
    # This queue is owned by the Python helper, not the editor or any other application.
    desktop = user.GetDesktopWindow
    desktop.restype = w.HWND
    rect = w.RECT()
    rectof = user.GetWindowRect
    rectof.argtypes = [w.HWND,c.POINTER(w.RECT)]
    hwnd = desktop()
    anchor = [clock(),time.time_ns()]
    block = 5_000_000
    def tick():
        nonlocal counts
        a = clock()
        peek(c.byref(msg),None,0,0,0)
        b = clock()
        rectof(hwnd,c.byref(rect))
        d = clock()
        time.sleep(.006 if round_number==1 else .002)
        e = clock()
        counts += 1
        if b-a>=block or d-b>=block or e-d>=15_000_000:
            spans.append([a,b,d,e])
    # A pre-launch control for the same GUI API on this machine.
    while round_number==2 and (clock()-anchor[0])<30_000_000_000:
        tick()
    launch = [clock(),time.time_ns()]
    with subprocess.Popen(command) as process:
        while process.poll() is None:
            tick()
    sample = dict(launch=launch,counts=counts,spans=spans,anchor=anchor,end=[clock(),time.time_ns()],exitCode=process.returncode)
    if round_number==1:
        sample.pop("launch")
    with (out/"queue.json").open("x") as file:
        json.dump(sample,file)
    print("Probe",counts,len(spans),[sum(row[j+1]-row[j]>30_000_000 for row in spans) for j in range(3)])
    return process.returncode

if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--launch",type=int,choices=[1,2],required=True)
    parser.add_argument("--output",type=Path,required=True)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Use a new output directory")
    command = [sys.executable,"-B",str(HERE/"run.py"),"pace","--exe",str(EDITOR),
               "--output",str(args.output),*options(1)]
    raise SystemExit(diagnostic(args.output,command,args.launch))
