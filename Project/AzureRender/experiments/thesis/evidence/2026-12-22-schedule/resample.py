"""重建原始排程，并为设备内的秩检验计算受排程约束的参照分布。"""
import argparse
from collections import Counter, defaultdict
from fractions import Fraction
from importlib.util import module_from_spec, spec_from_file_location
from itertools import permutations, product
import json
from math import isfinite, perm, prod
from pathlib import Path
from random import Random
from statistics import median
import sys

HERE = Path(__file__).resolve().parent
MEASUREMENTS = HERE.parent / "2026-12-13-manuscript"
# Python 同名标准库 trace 可能已加载。按归档脚本的实际路径读取。
sys.path.insert(0, str(MEASUREMENTS))
try:
    from ranks import friedman, holm, mann_whitney, signed_rank
    spec = spec_from_file_location("thesis_measurements", MEASUREMENTS / "trace.py")
    evidence = module_from_spec(spec)
    spec.loader.exec_module(evidence)
finally:
    sys.path.pop(0)

DEVICES, LOADS, METRICS = evidence.DEVICES, evidence.LOADS, evidence.METRICS
PAIRS, PATHS, PLAN = evidence.PAIRS, evidence.PATHS, evidence.PLAN
check = evidence.check

ORDERS = tuple(permutations(range(3)))
LABELS = ("S/T", "D/T", "D/S")
SEED = 20261112


def rebuild(seed):
    """按冻结脚本的设备、尺寸、网格、路径和随机调用顺序重建全部 40 组。"""
    rng = Random(seed)
    groups = list(product(("pixel6", "rtx4060"), ((1920, 1080), (2560, 1440)), ("low", "high")))
    choices = [rng.sample(ORDERS, 5) for _ in groups]
    result = []
    for rep in range(1, 6):
        indices = list(range(len(groups)))
        rng.shuffle(indices)
        for i in indices:
            device, (width, height), complexity = groups[i]
            result.append(dict(block=len(result)+1, repeat=rep, device=device, width=width,
                               height=height, complexity=complexity,
                               paths=[PATHS[p] for p in choices[i][rep-1]]))
    return result


def load_blocks():
    with evidence.public_archive() as archive:
        plan = json.loads(archive.read("frozen/formal-plan.json"))
        check(plan["seed"] == SEED and plan["blocks"] == rebuild(SEED), "frozen schedule")
        # inputs 核对原始帧、均值、P95、方差、启动先后和暂停位置。
        blocks = evidence.inputs(archive)
    return blocks


def validate(blocks):
    """一台设备内按负载分层。每一层的路径次序均须互异。"""
    check(blocks and len({b.device for b in blocks}) == 1, "one non-empty device series")
    check(len({b.number for b in blocks}) == len(blocks), "duplicate block")
    groups = defaultdict(list)
    for b in blocks:
        check(len(b.order) == 3 and set(b.order) == set(PATHS), "bad order")
        groups[b.load].append(b)
    for group in groups.values():
        check(len({b.order for b in group}) == len(group) <= 5, "repeated order or excess blocks")
    return groups


def ranks_at_positions(b, metric):
    values = [b.runs[PATHS.index(p)][metric] for p in b.order]
    check(all(map(isfinite, values)), "non-finite observation")
    check(len(set(values)) == 3, "tied within-block values")
    order = sorted(values)
    return tuple(order.index(x)-1 for x in values)


def stratum_null(positions):
    """固定每次启动所在位置的响应秩，枚举同一负载内无放回的分配。"""
    states = Counter()
    for assignment in permutations(ORDERS, len(positions)):
        sums = [0, 0, 0]
        for ranks, paths in zip(positions, assignment):
            for rank, path in zip(ranks, paths):
                sums[path] += rank
        states[tuple(sums)] += 1
    return states


def omnibus(blocks, metric):
    groups = validate(blocks)
    dist = Counter({(0, 0, 0): 1})
    observed = [0, 0, 0]
    for group in groups.values():
        positions = [ranks_at_positions(b, metric) for b in group]
        for b, scores in zip(group, positions):
            for path, rank in zip(b.order, scores):
                observed[PATHS.index(path)] += rank
        within = stratum_null(positions)
        combined = Counter()
        for a, count in dist.items():
            for b, weight in within.items():
                combined[tuple(x+y for x, y in zip(a, b))] += count*weight
        dist = combined
    total = prod(perm(6, len(g)) for g in groups.values())
    check(sum(dist.values()) == total, "omnibus assignment count")
    # 样本量固定，中心秩和的平方和与 Friedman Q 成正比。
    score = sum(x*x for x in observed)
    tail = sum(w for key, w in dist.items() if sum(x*x for x in key) >= score)
    values = [[row[metric] for row in b.runs] for b in blocks]
    q, _, reference = friedman(values)
    check(q == score/len(blocks), "Friedman statistic")
    return dict(statistic=q, independentP=reference, tail=tail, assignments=total)


def paired(blocks, metric, pair):
    """固定第三路径的位置，保留两条目标路径在同层内的无放回限制。"""
    validate(blocks)
    check(pair in PAIRS, "unexpected pair")
    a, b = pair
    third = PATHS[3-a-b]
    deltas = [item.runs[a][metric] - item.runs[b][metric] for item in blocks]
    check(all(map(isfinite, deltas)), "non-finite difference")
    w, _, reference = signed_rank(deltas)
    ranks = {x: i+1 for i, x in enumerate(sorted(map(abs, deltas)))}
    cells = defaultdict(int)
    for item, delta in zip(blocks, deltas):
        # 每个单元格有 1 或 2 个区组。两次出现时只能一正一反地安排两条路径。
        key = (item.load, item.order.index(third))
        cells[key] += ranks[abs(delta)] * (1 if delta > 0 else -1)
    observed = abs(sum(cells.values()))
    check(2*w + observed == sum(ranks.values()), "signed-rank statistic")
    # 不同排程可以得到相同的总秩和。累加计数，保留所有分配的权重。
    dist = Counter({0: 1})
    for score in cells.values():
        nxt = Counter()
        for value, count in dist.items():
            nxt[value+score] += count
            nxt[value-score] += count
        dist = nxt
    total = 2**len(cells)
    check(sum(dist.values()) == total, "pair assignment count")
    tail = sum(count for d, count in dist.items() if abs(d) >= observed)
    return dict(statistic=w, independentP=reference, tail=tail, assignments=total)


def adjust(family):
    """每个族独立校正并保留整数尾数、分母和未舍入判定。"""
    probabilities = [Fraction(row["tail"], row["assignments"]) for row in family]
    baseline = holm([row["independentP"] for row in family])
    # 原脚本支持数值概率。新分布全程保留有理数，阈值按 1/20 比较。
    for row, p, adjusted, old in zip(family, probabilities, holm(probabilities), baseline):
        row.update(independentHolm=old, constrainedP=float(p), constrainedHolm=float(adjusted),
                   thresholdChanged=(adjusted <= Fraction(1, 20)) != (old <= .05))
    return family


def load_contrasts(blocks):
    """仅作分层描述。不同设备之间没有随机分配，不用路径顺序置换检验 H2。"""
    result = []
    for label, pair in zip(LABELS, PAIRS):
        rows = []
        for load in LOADS:
            x, y = [[b.percent(*pair) for b in blocks if b.device == device and b.load == load]
                    for device in ("pixel6", "rtx4060")]
            u, _, _ = mann_whitney(x, y)
            rows.append(dict(load=load, phoneN=len(x), laptopN=len(y), phoneMedianPct=median(x),
                             laptopMedianPct=median(y), gapPoints=median(x)-median(y),
                             phoneGreater=u, crossDevicePairs=len(x)*len(y)))
        effects = [Fraction(2*r["phoneGreater"], r["crossDevicePairs"])-1 for r in rows]
        result.append(dict(comparison=label, workloads=rows, equalWeightRankEffect=float(sum(effects)/len(effects))))
    return result


def calculate():
    blocks = load_blocks()
    rows = []
    for device in DEVICES:
        sample = [b for b in blocks if b.device == device]
        global_family = []
        for k, metric in enumerate(METRICS):
            global_family.append(dict(device=device, outcome=metric, contrast="all",
                                      **omnibus(sample, k)))
        rows.extend(adjust(global_family))
        for k, metric in enumerate(METRICS):
            pairs = [dict(device=device, outcome=metric, contrast=name, **paired(sample, k, pair))
                     for pair, name in zip(PAIRS, ("S-T", "D-T", "D-S"))]
            rows.extend(adjust(pairs))
    return dict(planSha256=PLAN, seed=SEED, matchedPlanBlocks=40, acceptedBlocks=len(blocks),
                acceptedRuns=3*len(blocks), tests=rows, byWorkload=load_contrasts(blocks))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", action="store_true", help="将复算值输出到标准输出")
    args = parser.parse_args()
    result = calculate()
    if args.json:
        print(json.dumps(result, indent=2, allow_nan=False))
        return
    saved = json.loads((HERE/"results.json").read_bytes())
    check(result == saved, "schedule sensitivity results changed")
    swaps = sum(r["thresholdChanged"] for r in result["tests"])
    print(f"{result['matchedPlanBlocks']} scheduled blocks, {result['acceptedBlocks']} complete, "
          f"{len(result['tests'])} comparisons checked, {swaps} Holm threshold changes.")


if __name__ == "__main__":
    main()
