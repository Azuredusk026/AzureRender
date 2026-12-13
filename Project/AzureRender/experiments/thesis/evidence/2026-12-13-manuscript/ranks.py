"""Exact rank distributions for the untied, complete blocks in the manuscript."""
from collections import Counter
from functools import lru_cache
from itertools import permutations
from math import comb


def holm(probabilities):
    """One family at a time, in the order of the original comparisons."""
    adjusted = [0.] * len(probabilities)
    bound = 0.
    for i, k in enumerate(sorted(range(len(probabilities)), key=probabilities.__getitem__)):
        bound = max(bound, (len(probabilities) - i) * probabilities[k])
        adjusted[k] = min(1., bound)
    return adjusted


@lru_cache(None)
def friedman_null(n):
    # Ranks centred at 2. The third sum is fixed by the first two.
    states = Counter({(0, 0): 1})
    for _ in range(n):
        nxt = Counter()
        for (a, b), count in states.items():
            for x, y, _ in permutations((-1, 0, 1)):
                nxt[a+x, b+y] += count
        states = nxt
    null = Counter()
    for (a, b), count in states.items():
        null[a*a + b*b + (a+b)**2] += count
    return null


def friedman(triples):
    n = len(triples)
    if not n or any(len(v) != 3 or len(set(v)) != 3 for v in triples):
        raise ValueError("Expected three distinct observations within each block")
    sums = [sum(sorted(v).index(v[i]) - 1 for v in triples) for i in range(3)]
    observed = sum(v*v for v in sums)
    tail = sum(count for k, count in friedman_null(n).items() if k >= observed)
    return observed/n, observed/(2*n*n), tail/(6**n)


def signed_rank(delta):
    """Two-sided exact Wilcoxon test by subset sums of positive ranks."""
    n = len(delta)
    absolute = sorted(map(abs, delta))
    if not n or not absolute[0] or len(set(absolute)) != n:
        raise ValueError("Zero or tied absolute difference requires another null distribution")
    total = n*(n+1)//2
    pos = sum(absolute.index(v)+1 for v in delta if v > 0)
    observed = min(pos, total-pos)
    counts = [1] + [0]*total
    for r in range(1, n+1):
        for s in range(total, r-1, -1):
            counts[s] += counts[s-r]
    tail = sum(c for k, c in enumerate(counts) if min(k, total-k) <= observed)
    return observed, (2*pos-total)/total, tail/(2**n)


@lru_cache(None)
def u_null(n, m):
    """Append the last phone or laptop observation to a sorted label sequence."""
    if not n or not m:
        return (1,)
    counts = list(u_null(n, m-1)) + [0]*n
    for k, c in enumerate(u_null(n-1, m)):
        counts[k+m] += c
    return tuple(counts)


def mann_whitney(phone, laptop):
    n, m = len(phone), len(laptop)
    if not n or not m or len(set(phone + laptop)) != n+m:
        raise ValueError("Expected two nonempty samples without tied ratios")
    observed = sum(a > b for a in phone for b in laptop)
    tail = sum(c for u, c in enumerate(u_null(n, m))
               if abs(2*u-n*m) >= abs(2*observed-n*m))
    return observed, 2*observed/(n*m)-1, tail/comb(n+m, n)
