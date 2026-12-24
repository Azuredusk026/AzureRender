"""Sensitivity summaries using only the accepted sphere records."""
from collections import Counter
from itertools import combinations
import argparse
from pathlib import Path
from statistics import median
from math import comb
from results import DEVICES, LABELS, LOADS, PAIRS, check, read, read_blocks, rs, save


def stratified(systems,a,b):
    distribution = Counter({0:1})
    scores = []
    for load in LOADS:
        values = [[x.percent(a,b) for x in group if x.load==load] for group in systems]
        ordered = sorted(values[0]+values[1])
        check(len(set(ordered))==10,'tied or missing percentages')
        # For five observations ranked 1 to 10 the smallest possible rank sum is 15.
        scores.append(sum(ordered.index(x)+1 for x in values[0])-15)
        partial = Counter(sum(xs)-15 for xs in combinations(range(1,11),5))
        combined = Counter()
        for x,n in distribution.items():
            for y,k in partial.items():
                combined[x+y] += n*k
        distribution = combined
    total = sum(distribution.values())
    check(total==comb(10,5)**4,'allocation count')
    tail = sum(n for x,n in distribution.items() if abs(x-50)>=abs(sum(scores)-50))
    return dict(workloadU=scores,rankEffect=sum(scores)/50-1,assignments=total,tail=tail,p=tail/total)


def calculate(root):
    systems = [read_blocks(root,dev)[0] for dev in DEVICES]
    previous = read(root/'results.json')
    result = dict(stratified=[],windows={})
    for name,(a,b),old in zip(LABELS,PAIRS,previous['cross'],strict=True):
        data = stratified(systems,a,b)
        check(abs(data['rankEffect']-old['equalWeight'])<1e-10,'stratified effect')
        result['stratified'].append(dict(contrast=name,**data))
    for row,p in zip(result['stratified'],rs.holm([r['p'] for r in result['stratified']])):
        row['holm'] = p
    for dev,blocks in zip(DEVICES,systems):
        result['windows'][dev] = {}
        for label,metric in [('First 200',5),('Last 200',6)]:
            row = dict(n=len(blocks))
            for key,(a,b) in zip(LABELS,PAIRS):
                values = [x.percent(a,b,metric) for x in blocks]
                row[key] = dict(median=median(values),lower=sum(x<0 for x in values))
            result['windows'][dev][label] = row
    return result


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('root',type=Path)
    root = parser.parse_args().root
    summary = calculate(root)
    file = root/'sensitivity.json'
    if not file.exists():
        save(file,summary)
    check(summary==read(file),'changed sensitivity results')
    print(summary)
