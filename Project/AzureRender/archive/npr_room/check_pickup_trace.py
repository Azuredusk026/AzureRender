"""Check one pickup and return in a renderer pose trace."""

import argparse
import json
import math
from pathlib import Path


def check(rows, *, actor, clip, placed, held, shadow, required=()):
    """Check actual draw membership, including both sides of each transition."""
    names = [actor, placed, held, shadow, *required]
    if len(set(names)) != len(names) or not all(names):
        raise ValueError("Trace roles must name distinct nodes")
    count = held_count = 0
    transitions = []
    previous = None
    for row in rows:
        nodes = row["nodes"]
        if actor not in nodes or nodes[actor]["animation"]["clip"] != clip:
            continue
        frame = row["frame"]
        seconds = nodes[actor]["animation"]["seconds"]
        if not math.isfinite(seconds) or seconds < 0:
            raise ValueError(f"Invalid clip time at frame {frame}")
        on_surface = placed in nodes
        if previous is not None:
            last, time, visible = previous
            if frame != last + 1 or seconds < time:
                raise ValueError(f"Discontinuous clip at frame {frame}")
            if visible != on_surface:
                transitions.append(dict(frame=frame, seconds=round(seconds, 6), placed=on_surface))
        elif not on_surface:
            raise ValueError("Expected an initially placed object")
        if (held in nodes) == on_surface or (shadow in nodes) != on_surface:
            raise ValueError(f"Object and shadow visibility disagree at frame {frame}")
        for name in required:
            if name not in nodes:
                raise ValueError(f"Missing {name} at frame {frame}")
        count += 1
        held_count += int(not on_surface)
        previous = frame, seconds, on_surface
    if len(transitions) != 2:
        raise ValueError("Expected exactly one pickup and one return")
    return dict(frames=count, heldFrames=held_count, transitions=transitions)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--clip", type=int, required=True)
    for role in ("actor", "placed", "held", "shadow"):
        parser.add_argument("--" + role, required=True)
    parser.add_argument("--required", action="append", default=[])
    args = vars(parser.parse_args())
    with args.pop("trace").open(encoding="utf-8") as trace:
        print(json.dumps(check(map(json.loads, trace), **args)))


if __name__ == "__main__":
    main()
