"""Block deletion and within-workload order diagnostics for the frozen T7 observations."""
import argparse
from collections import defaultdict
from gzip import decompress
import json
from pathlib import Path
from statistics import mean, median

from sensitivity import analyse, checked


def diagnostics(folder):
    # Require the reviewed index, plan, frames and image agreement before grouping.
    reference = analyse(folder)
    index = json.loads((folder / "formal-index.json").read_bytes())
    plan = checked((folder / "formal-plan.json").read_bytes(), index["planSha256"])
    assignments = {row["block"]: row for row in plan["blocks"]}
    observations = defaultdict(dict)
    for row in index["accepted"]:
        block, path = row["block"], row["path"]
        if assignments[block]["paths"][row["position"] - 1] != path:
            raise ValueError(f"Order mismatch for block {block}")
        raw = checked(decompress((folder / row["raw"]).read_bytes()), row["rawSha256"])
        observations[block][path] = mean(raw["gpuMs"])

    report = {}
    for device, contrasts in reference.items():
        values = {}
        workloads = defaultdict(lambda: {"drlrFirst": [], "subpassesFirst": []})
        for block, times in sorted(observations.items()):
            row = assignments[block]
            if row["device"] != device:
                continue
            values[block] = 100 * (times["drlr"] / times["subpasses"] - 1)
            key = f'{row["width"]}x{row["height"]}-{row["complexity"]}'
            order = row["paths"]
            first = order.index("drlr") < order.index("subpasses")
            workloads[key]["drlrFirst" if first else "subpassesFirst"].append(block)

        baseline = median(values.values())
        if baseline != contrasts["drlr/subpasses"]["all"]["medianPct"]:
            raise ValueError(f"Median mismatch for {device}")
        omitted = {k: median(v for b, v in values.items() if k != b) for k in values}
        report[device] = {
            "medianPct": baseline,
            "deleteOneMedianPct": omitted,
            "orderByWorkload": {
                key: {order: {"blocks": ids, "medianPct": median(values[i] for i in ids) if ids else None}
                      for order, ids in groups.items()}
                for key, groups in sorted(workloads.items())
            },
        }
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    print(json.dumps(diagnostics(parser.parse_args().folder), indent=2))
