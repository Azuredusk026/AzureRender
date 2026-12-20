"""同步验证的对照序列，保留每条路径命令的位置，改变路径选择。"""
import argparse
from pathlib import Path
import sys

import run

ORDERS = {"repeat": (1,2,0), "same": (0,0,0), "reverse": (2,1,0)}


def sequence(order):
    actions = run.test_sequence()
    switches = [x for x in actions if x["operation"]=="npr.preview" and "path" in x["parameters"]]
    if [x["frame"] for x in switches]!=[24,28,32]:
        raise ValueError("Changed preview program")
    for entry,path in zip(switches,ORDERS[order],strict=True):
        entry["parameters"]["path"] = path
    return actions


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("order",choices=ORDERS)
    parser.add_argument("exe",type=Path)
    parser.add_argument("output",type=Path)
    args = parser.parse_args()
    actions = sequence(args.order)
    # Keep the initial experiment and launcher files immutable.
    # The child receipt includes the actual actions.json for this control.
    sys.argv=[run.__file__,"validate","--exe",str(args.exe),"--output",str(args.output)]
    run.test_sequence=lambda:actions
    run.main()
