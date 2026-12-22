"""用小样本逐项遍历和归档数据复核条件分配，不依赖原稿或本机实验目录。"""
from collections import Counter
from dataclasses import replace
from decimal import Decimal, ROUND_HALF_UP
from itertools import permutations, product
import json
from math import inf, nan
import unittest

import resample as rs


def block(number, order, values, load="1080p low"):
    return rs.evidence.Block(number, "pixel6", load, number,
                             tuple(rs.PATHS[i] for i in order), tuple((v,) for v in values))


def brute_force(blocks, pair=None):
    """直接列出所有 6^n 种标签分配，再逐一筛掉禁用次序。"""
    def statistic(rows):
        if pair is None:
            ranks = [[sorted(r).index(v)+1 for v in r] for r in rows]
            return sum(sum(col)**2 for col in zip(*ranks))
        a, b = pair
        deltas = [r[a]-r[b] for r in rows]
        absolute = sorted(map(abs, deltas))
        return abs(sum((absolute.index(abs(d))+1)*(1 if d > 0 else -1) for d in deltas))

    values = [[v[0] for v in b.runs] for b in blocks]
    observed = statistic(values)
    third = None if pair is None else next(p for j, p in enumerate(rs.PATHS) if j not in pair)
    positions = [[v[rs.PATHS.index(p)] for p in b.order] for v, b in zip(values, blocks)]
    n = tail = 0
    for orders in product(permutations(rs.PATHS), repeat=len(blocks)):
        if len({(b.load, o) for b, o in zip(blocks, orders)}) != len(blocks):
            continue
        if third and any(b.order.index(third) != o.index(third) for b, o in zip(blocks, orders)):
            continue
        rows = [[pos[o.index(p)] for p in rs.PATHS] for pos, o in zip(positions, orders)]
        n += 1
        tail += statistic(rows) >= observed
    return tail, n


class SmallSamples(unittest.TestCase):
    def setUp(self):
        self.blocks = [block(1, (0, 1, 2), (1, 4, 9)), block(2, (1, 0, 2), (6, 2, 13)),
                       block(3, (0, 2, 1), (7, 9, 1)), block(4, (0, 1, 2), (2, 8, 30), "1440p high")]

    def test_omnibus_matches_direct_enumeration(self):
        for size in range(1, 5):
            sample = self.blocks[:size]
            actual = rs.omnibus(sample, 0)
            self.assertEqual((actual["tail"], actual["assignments"]), brute_force(sample))

    def test_all_pairs_match_direct_enumeration(self):
        for size, pair in product(range(1, 5), rs.PAIRS):
            with self.subTest(size=size, pair=pair):
                sample = self.blocks[:size]
                actual = rs.paired(sample, 0, pair)
                self.assertEqual((actual["tail"], actual["assignments"]), brute_force(sample, pair))

    def test_same_third_position_couples_flips_only_within_load(self):
        a, b, c, d = self.blocks
        for sample, total in [([a, b], 2), ([a, c], 4), ([a, d], 4), ([a, b, c, d], 8)]:
            self.assertEqual(rs.paired(sample, 0, (1, 0))["assignments"], total)

    def test_zero_observed_sum_and_equal_scores_keep_multiplicity(self):
        sample = [block(1, (0, 1, 2), (2, 3, 8)), block(2, (0, 2, 1), (3, 5, 12)),
                  block(3, (2, 0, 1), (6, 3, 1))]
        actual = rs.paired(sample, 0, (1, 0))
        self.assertEqual((actual["tail"], actual["assignments"]), (8, 8))
        self.assertEqual(actual["statistic"], 3)
        # 三列秩和相同时 Q = 0，含等号的上尾保留全部排程。
        balanced = [block(i, order, row) for i, (order, row) in enumerate(zip(
            permutations(range(3)), [(1, 2, 3), (2, 3, 1), (3, 1, 2)]), 1)]
        q = rs.omnibus(balanced, 0)
        self.assertEqual((q["statistic"], q["tail"], q["assignments"]), (0, 120, 120))

    def test_invalid_blocks_and_paths(self):
        a, b, *_ = self.blocks
        for sample in [[], [a, a], [a, replace(b, order=a.order)], [a, replace(b, device="rtx4060")],
                       [replace(a, order=("subpasses",)*3)],
                       [block(i, o, (1, 2, 3)) for i, o in enumerate(permutations(range(3)), 1)]]:
            with self.assertRaises(ValueError):
                rs.omnibus(sample, 0)
        with self.assertRaises(ValueError):
            rs.paired([a], 0, (0, 0))

    def test_zero_ties_and_nonfinite_data_rejected(self):
        a = self.blocks[0]
        for x in (1, nan, inf):
            b = block(2, (0, 2, 1), (1, x, 12))
            with self.assertRaises(ValueError):
                rs.omnibus([a, b], 0)
            with self.assertRaises(ValueError):
                rs.paired([a, b], 0, (1, 0))
        with self.assertRaises(ValueError):
            rs.paired([a, block(2, (2, 1, 0), (8, 5, 1))], 0, (1, 0))

    def test_exact_threshold_and_holm_monotonicity(self):
        family = [dict(tail=n, assignments=120, independentP=p) for n, p in [(4, .04), (2, .02), (3, .03)]]
        result = rs.adjust(family)
        self.assertEqual([r["constrainedHolm"] for r in result], [.05]*3)
        self.assertTrue(all(r["thresholdChanged"] for r in result))


class FrozenSchedule(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.result = rs.calculate()
        cls.rows = cls.result["tests"]

    def test_all_40_draws_and_rounds(self):
        with rs.evidence.public_archive() as archive:
            expected = json.loads(archive.read("frozen/formal-plan.json"))["blocks"]
        self.assertEqual(rs.rebuild(rs.SEED), expected)
        self.assertNotEqual(rs.rebuild(rs.SEED+1), expected)
        self.assertEqual(Counter(r["repeat"] for r in expected), {i: 8 for i in range(1, 6)})
        self.assertEqual(len({(r["device"], r["height"], r["complexity"], tuple(r["paths"]))
                              for r in expected}), 40)

    def test_results_and_decisions(self):
        self.assertEqual(self.result, json.loads((rs.HERE/"results.json").read_bytes()))
        self.assertEqual([self.result[k] for k in ("matchedPlanBlocks", "acceptedBlocks", "acceptedRuns")],
                         [40, 30, 90])
        self.assertEqual(len({(r["device"], r["outcome"], r["contrast"]) for r in self.rows}), 32)
        self.assertEqual(len(self.rows), 32)
        self.assertFalse(any(r["thresholdChanged"] for r in self.rows))
        for column in ("independentHolm", "constrainedHolm"):
            self.assertEqual(Counter(r["contrast"] == "all" for r in self.rows if r[column] <= .05),
                             {True: 5, False: 10})

    def test_assignment_counts_and_notable_probabilities(self):
        totals = {"pixel6": (1866240000, 2048, 1024, 1024), "rtx4060": (16796160000, 2048, 2048, 2048)}
        for row in self.rows:
            slot = ("all", "S-T", "D-T", "D-S").index(row["contrast"])
            self.assertEqual(row["assignments"], totals[row["device"]][slot])
            self.assertEqual(row["constrainedP"], row["tail"]/row["assignments"])
        gpu = [r["constrainedHolm"] for r in self.rows if r["device"] == "pixel6"
               and r["outcome"] == "GPU mean" and r["contrast"] != "all"]
        self.assertEqual(gpu, [.0029296875, .0078125, .83984375])
        variance = next(r for r in self.rows if r["device"] == "rtx4060"
                        and r["outcome"] == "GPU variance" and r["contrast"] == "D-S")
        self.assertEqual((variance["constrainedP"], variance["constrainedHolm"]), (.029296875, .087890625))

        # 文稿旁的速查表取十进制四舍五入，概率来自完整精度的判定记录。
        lines = (rs.HERE/"README.md").read_text(encoding="utf-8").splitlines()
        shown = [line.strip("|").split("|") for line in lines if line.startswith(("| Pixel 6 |", "| RTX 4060 |"))]
        expected = {(r["device"], r["outcome"], r["contrast"]): r["constrainedHolm"] for r in self.rows}
        for columns, (device, metric) in zip(shown, product(rs.DEVICES, rs.METRICS), strict=True):
            self.assertEqual(columns[0].strip(), rs.DEVICES[device])
            for cell, key in zip(columns[2:], ("all", "S-T", "D-T", "D-S"), strict=True):
                value = Decimal(str(expected[device, metric, key]))
                actual = Decimal(cell.strip())
                self.assertEqual(value.quantize(actual, rounding=ROUND_HALF_UP), actual)

    def test_equal_weights_do_not_pool_cross_workload_pairs(self):
        effects = self.result["byWorkload"]
        self.assertEqual([r["comparison"] for r in effects], ["S/T", "D/T", "D/S"])
        self.assertEqual([r["equalWeightRankEffect"] for r in effects], [-.84375, -.90625, -.15625])
        for row in effects:
            cells = row["workloads"]
            self.assertEqual([r["load"] for r in cells], list(rs.LOADS))
            self.assertEqual(sum(r["phoneN"] for r in cells), 14)
            self.assertEqual(sum(r["laptopN"] for r in cells), 16)
            average = sum(2*r["phoneGreater"]/(r["phoneN"]*r["laptopN"])-1 for r in cells)/4
            self.assertAlmostEqual(row["equalWeightRankEffect"], average)


if __name__ == "__main__":
    unittest.main()
