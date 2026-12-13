"""Reproduce the exploratory comparisons for the 30 complete blocks (Python 3.11+)."""
import argparse
from collections import defaultdict
from gzip import decompress
from hashlib import sha256
import json
from pathlib import Path
from statistics import mean, median, variance


def checked(data, digest):
    if sha256(data).hexdigest() != digest:
        raise ValueError(f"Source differs from the archived snapshot ({digest})")
    return json.loads(data)


def summarize(pairs):
    values = [100 * (a["time"] / b["time"] - 1) for a, b in pairs]
    return {
        "blocks": len(values),
        "medianPct": median(values),
        "lowerMean": sum(x < 0 for x in values),
        "lowerVariance": sum(a["variance"] < b["variance"] for a, b in pairs),
    }


def analyse(folder):
    index = checked((folder / "formal-index.json").read_bytes(),
                    "189e9c8f827e9d9ebc27df52512107b32d48fb9e7b0195ffb32eea17ba934d27")
    plan = checked((folder / "formal-plan.json").read_bytes(), index["planSha256"])
    blocks = defaultdict(dict)
    for row in index["accepted"]:
        raw = checked(decompress((folder / row["raw"]).read_bytes()), row["rawSha256"])
        times = raw["gpuMs"]
        if len(times) != plan["frames"] or raw["warmup"] != plan["warmup"]:
            raise ValueError("Unexpected frame count")
        blocks[row["block"]][row["path"]] = {
            "time": mean(times), "variance": variance(times),
            "position": row["position"], "image": row["imageSha256"],
        }
    if sorted(blocks) != list(range(1, 31)):
        raise ValueError("Expected the first 30 blocks")
    for block in blocks.values():
        if len(block) != 3 or len({x["image"] for x in block.values()}) != 1:
            raise ValueError("Incomplete or mismatched block")

    report = {}
    for device in ("pixel6", "rtx4060"):
        assignments = [x for x in plan["blocks"] if x["device"] == device and x["block"] in blocks]
        contrasts = {}
        for a, b in (("subpasses", "traditional"), ("drlr", "traditional"), ("drlr", "subpasses")):
            pairs = [(blocks[x["block"]][a], blocks[x["block"]][b]) for x in assignments]
            balanced = [pair for pair, x in zip(pairs, assignments, strict=True) if x["repeat"] <= 3]
            contrasts[f"{a}/{b}"] = {
                "all": summarize(pairs),
                "firstThreeRounds": summarize(balanced),
                "numeratorFirst": summarize([(x, y) for x, y in pairs if x["position"] < y["position"]]),
                "denominatorFirst": summarize([(x, y) for x, y in pairs if x["position"] > y["position"]]),
            }
        report[device] = contrasts
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="Frozen plan, index and formal/ directory")
    print(json.dumps(analyse(parser.parse_args().folder), indent=2))

