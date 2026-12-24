"""Check the numerical evidence independently, including tied paired differences."""
import argparse
from decimal import Decimal
import itertools
from pathlib import Path
import json
import numpy as np
from statistics import mean, variance

from results import DEVICES, LOADS, PAIRS, PATHS, WORK, check, compute, digest, read, read_blocks


def enumerate_pairs(blocks, a, b, metric, row):
    # Pairwise comparison of magnitudes yields twice each midrank.
    delta = [round(Decimal(str(x.runs[a][metric]))-Decimal(str(x.runs[b][metric])),12)
             for x in blocks]
    mags = [abs(x) for x in delta]
    ranks = np.array([(1 if v>0 else -1) *
                      (1+sum(int(w<abs(v))+int(w<=abs(v)) for w in mags))
                      for v in delta],dtype=np.int32)
    observed = abs(ranks.sum())
    check(min(ranks[ranks>0].sum(),-ranks[ranks<0].sum())/2==row['statistic'],'rank statistic')
    check(row['ties']==len(delta)-len(set(mags)),'tie count')
    check(row['effect']==ranks.sum()/np.abs(ranks).sum(),'effect')
    # Exhaust all sign vectors in batches, without a rank-sum recurrence.
    count = 0
    n = 1<<len(delta)
    bit = np.arange(len(delta),dtype=np.int32)
    for start in range(0,n,16384):
        masks = np.arange(start,min(n,start+16384),dtype=np.int32)[:,None]
        signs = 1-2*((masks>>bit)&1)
        count += int((abs(signs@ranks)>=observed).sum())
    check(count/n==row['independentP'],'unrestricted enumeration')
    # At each load accept only distinct complete orders after the proposed swaps.
    swapped = {PATHS[a]:PATHS[b],PATHS[b]:PATHS[a]}
    strata = []
    for load in LOADS:
        indices = [i for i,x in enumerate(blocks) if x.load==load]
        allowed = []
        for signs in itertools.product((1,-1),repeat=len(indices)):
            orders = [tuple(swapped.get(p,p) if s<0 else p for p in blocks[i].order)
                      for i,s in zip(indices,signs)]
            if len(set(orders))==len(indices):
                allowed.append(sum(int(ranks[i])*s for i,s in zip(indices,signs)))
        check(len(allowed)==8,'legal swaps')
        strata.append(allowed)
    sums = [sum(q) for q in itertools.product(*strata)]
    check(len(sums)==row['assignments']==4096 and
          sum(abs(q)>=observed for q in sums)==row['tail'],'restricted enumeration')


def compare(root):
    report = []
    for w,mesh in WORK:
        name = f'{w}-{mesh}.rgba'
        arrays = []
        for dev in DEVICES:
            file = root/dev/name
            pilot = read(root/dev/'plan.json')['pilot'][f'pilot-{w}-{mesh}-traditional']
            check(digest(file)==pilot['image'],'RGBA hash')
            arrays.append(np.fromfile(file,np.uint8).reshape(w*9//16,w,4))
        ids = np.argwhere((arrays[0]!=arrays[1]).any(axis=2))
        report.append(dict(name=name,different=len(ids),examples=[
            dict(x=int(x),y=int(y),rgba=[a[y,x].tolist() for a in arrays]) for y,x in ids[:10]]))
    return report


def audit(root):
    data = read(root/'results.json')
    check(json.loads(json.dumps(compute(root)))==data,'summary mismatch')
    ties,tests = 0,0
    for dev in DEVICES:
        blocks, runs = read_blocks(root,dev)
        for metric,rows in enumerate(data[dev]['pairwise']):
            for (a,b),row in zip(PAIRS,rows,strict=True):
                enumerate_pairs(blocks,a,b,metric,row)
                tests += 1
                ties += int(row['ties']>0)
        for run in runs:
            folder = root/dev/('block-%02d'%run['block'])
            attempt = read(folder/'accepted.json')['attempt']
            raw = read(folder/f'attempt-{attempt}'/(run['path']+'.json'))
            g = raw['gpuMs']
            vals = (mean(g),np.percentile(g,95,method='linear'),mean(raw['cpuRecordingMs']),variance(g))
            check(np.allclose(vals,run['metrics'][:4],atol=1e-12,rtol=1e-12),'metric definition')
    print(tests,'pairs,',ties,'with tied magnitudes. Exhausted 1048576 + 4096 assignments per pair.')
    print(json.dumps(compare(root),indent=1))


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('root',type=Path)
    audit(parser.parse_args().root)
