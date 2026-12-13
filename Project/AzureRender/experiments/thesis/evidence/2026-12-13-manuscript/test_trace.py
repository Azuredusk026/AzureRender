"""Small exact examples, negative checks and manuscript-specific regressions."""
from itertools import combinations, permutations, product
from math import comb
import unittest

from ranks import friedman, holm, mann_whitney, signed_rank, u_null
from trace import ARCHIVE, ZipFile, compare_cells, inputs, tables_from_runs


class RankTests(unittest.TestCase):
    def test_friedman(self):
        rows = [(1, 2, 3), (2, 1, 3), (1, 2, 3)]

        def score(triples):
            return sum((sum(column)-6)**2 for column in zip(*triples))

        k = score(rows)
        tail = sum(score(x) >= k for x in product(permutations((1, 2, 3)), repeat=3))
        self.assertEqual(friedman(rows), (k/3, k/18, tail/216))

    def test_signed(self):
        signs = [sum(a*b for a, b in zip((1, 2, 3, 4), s)) for s in product((-1, 1), repeat=4)]
        self.assertEqual(signed_rank([1, -2, 3, 4]),
                         (2, .6, sum(abs(v) >= 6 for v in signs)/16))

    def test_u(self):
        for n, m in ((3, 4), (4, 4)):
            values = [sum(p)-n*(n-1)//2 for p in combinations(range(n+m), n)]
            self.assertEqual(u_null(n, m), tuple(values.count(i) for i in range(n*m+1)))
            self.assertEqual(mann_whitney(list(range(n)), list(range(n, n+m)))[2], 2/comb(n+m, n))
        self.assertEqual(sum(u_null(14, 16)), comb(30, 14))

    def test_unsupported_cases(self):
        for function, arguments in [(friedman, ([(1, 1, 3)],)), (signed_rank, ([0, 2],)),
                                    (signed_rank, ([-1, 1],)), (mann_whitney, ([1, 2], [2, 3]))]:
            with self.assertRaises(ValueError):
                function(*arguments)

    def test_holm(self):
        self.assertEqual(holm([.02, .01, .011, .8]), [.04, .04, .04, .8])


class EvidenceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with ZipFile(ARCHIVE) as z:
            cls.blocks = inputs(z)

    def test_counterexample(self):
        phone = [b for b in self.blocks if b.device == "pixel6"]
        for path in (1, 2):
            self.assertEqual([b.number for b in phone if b.percent(path, 0) > 0], [29])
            self.assertTrue(all(b.percent(path, 0, 3) < 0 for b in phone))
        self.assertAlmostEqual(phone[0].percent(2, 1), 6.1660965574, places=8)

    def test_order(self):
        phone = [b for b in self.blocks if b.device == "pixel6"]
        groups = [[b for b in phone if (b.order.index("drlr") < b.order.index("subpasses")) == first]
                  for first in (True, False)]
        self.assertEqual([(sum(b.percent(2, 1) < 0 for b in group), len(group)) for group in groups],
                         [(7, 8), (2, 6)])
        rows = tables_from_runs(self.blocks)["4.10"]
        self.assertEqual(rows[2][4:], ["−0.93 (8)", "+1.34 (6)"])
        wrong = [r.copy() for r in rows]
        wrong[2][4:] = wrong[2][4:][::-1]
        with self.assertRaises(ValueError):
            compare_cells("4.10", wrong, rows)

    def test_units_and_precision(self):
        compare_cells("4.6", [["1.0849"]], [[1.08485]])
        for wrong in ("0.0011", "−1.0849", "1.085"):
            with self.assertRaises(ValueError):
                compare_cells("4.6", [[wrong]], [[1.08485]])


if __name__ == "__main__":
    unittest.main()
