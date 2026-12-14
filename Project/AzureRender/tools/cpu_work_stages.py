"""Audit CPU timing windows and attribute slow frames using the same frame indices."""
import argparse
import json
import math
from pathlib import Path


def _count(value):
    return type(value) is int and value >= 0


def _duration(value):
    return type(value) in (int, float) and math.isfinite(value) and value >= 0


def _validate(columns, rows, totals, offset):
    if (not isinstance(columns, list) or not columns
            or not all(isinstance(k, str) and k for k in columns)
            or len(set(columns)) != len(columns)):
        raise ValueError("Invalid CPU stage labels")
    if len(rows) != len(totals):
        raise ValueError("Unaligned CPU samples")
    for frame, (value, row) in enumerate(zip(totals, rows), offset+1):
        if (not _duration(value) or len(row) != len(columns)
                or not all(_duration(x) for x in row)
                or not math.isclose(math.fsum(row), value, abs_tol=1e-7, rel_tol=1e-10)):
            raise ValueError(f"Invalid CPU work breakdown at frame {frame}")


def summarize(cpu, warmup=0):
    """Warmup counts completed frames since launch, including evicted frames."""
    offset = cpu["sampleOffsetFrame"]
    completed = cpu["completedFrames"]
    if not all(_count(v) for v in (offset, completed, warmup)):
        raise ValueError("Invalid frame count")
    if not offset <= warmup < completed:
        raise ValueError(f"Requested samples unavailable, retained frames {offset+1}..{completed}")
    columns = cpu["workStageColumns"]
    rows = cpu["workStagesMs"]
    work = cpu["workSamplesMs"]
    if len(work) != completed-offset:
        raise ValueError("Unaligned CPU samples")
    _validate(columns, rows, work, offset)
    details = cpu.get("workDetails", {})
    if not isinstance(details, dict):
        raise ValueError("Invalid CPU detail groups")
    for parent, group in details.items():
        index = columns.index(parent)
        _validate(group["columns"], group["samplesMs"], [row[index] for row in rows], offset)

    indices = sorted(range(warmup-offset, len(work)), key=work.__getitem__)
    # Use nearest rank. Keep all ties at the threshold when explaining the tail.
    rank = (95*len(indices)+99)//100
    threshold = work[indices[rank-1]]
    tail = [i for i in indices if work[i] >= threshold]
    peak = indices[-1]

    def means(group):
        return {key: math.fsum(rows[i][j] for i in group)/len(group)
                for j, key in enumerate(columns)}

    return dict(samples=len(indices), rank=rank, workP95Ms=threshold,
                meanMs=means(indices), tailMeanMs=means(tail),
                tailFrames=sorted(offset+1+i for i in tail),
                peakFrame=offset+1+peak, peakWorkMs=work[peak],
                peakMs=dict(zip(columns, rows[peak])),
                peakDetailsMs={key: dict(zip(group["columns"], group["samplesMs"][peak]))
                               for key, group in details.items()})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--warmup", type=int, default=0,
                        help="Completed frames to exclude from the start of the run")
    args = parser.parse_args()
    try:
        timing = json.loads(args.report.read_bytes())
        result = summarize(timing["cpuFrame"], args.warmup)
    except (OSError, KeyError, TypeError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
