"""Independent review of the paired GPU contrasts using raw times and launch timestamps."""
from collections import defaultdict
from decimal import Decimal as D
from gzip import decompress
from hashlib import sha256
import csv
import json
from pathlib import Path
import sys
from zipfile import ZipFile


def require(ok, detail):
    if not ok:
        raise ValueError(detail)


def middle(series):
    ordered = sorted(series)
    n = len(ordered)
    return (ordered[(n-1)//2] + ordered[n//2])/2 if n else None


def check(x, y):
    require((x is None and y is None) or
            (x is not None and y is not None and abs(x-D(str(y))) < D('1e-10')), (x, y))


def audit(source, diagnostics, paired):
    blocks = defaultdict(dict)
    with ZipFile(source) as archive:
        rows = json.loads(archive.read('frozen/formal-index.json'))['accepted']
        for row in rows:
            raw = decompress(archive.read('frozen/' + row['raw']))
            require(sha256(raw).hexdigest() == row['rawSha256'], row['raw'])
            times = json.loads(raw, parse_float=D)['gpuMs']
            require(len(times) == 1000, row['raw'])
            avg = sum(times)/D(len(times))
            check(avg, row['gpuMeanMs'])
            var = sum((v-avg)**2 for v in times)/D(len(times)-1)
            group = blocks[row['block']]
            require(row['path'] not in group, row['raw'])
            group[row['path']] = (row, avg, var)
    require(len(rows) == 90 and set(blocks) == set(range(1,31)), 'coverage')
    changes = defaultdict(dict)
    order = defaultdict(lambda: {'drlrFirst': [], 'subpassesFirst': []})
    variances = defaultdict(list)
    for block, group in sorted(blocks.items()):
        local, sub, conv = (group[p] for p in ('drlr','subpasses','traditional'))
        rows = sorted([v[0] for v in group.values()], key=lambda x: x['startedUtc'])
        require([r['position'] for r in rows] == [1,2,3], block)
        for key in ('device','width','height','complexity','imageSha256'):
            require(len({r[key] for r in rows}) == 1, (block,key))
        r = rows[0]
        dev, w, c = r['device'], r['width'], r['complexity']
        label = f"{w}x{r['height']}-{c}"
        changes[dev][block] = 100*(local[1]-sub[1])/sub[1]
        first = 'drlrFirst' if local[0]['startedUtc'] < sub[0]['startedUtc'] else 'subpassesFirst'
        order[dev,label][first].append(block)
        for path in ('subpasses','drlr'):
            variances[dev,w,c,path].append(group[path][2]-conv[2])
    reference = json.loads(diagnostics.read_bytes())
    require(set(changes) == set(reference) == {'pixel6','rtx4060'}, 'devices')
    for dev, values in changes.items():
        ref = reference[dev]
        check(middle(values.values()),ref['medianPct'])
        keys = ref['deleteOneMedianPct']
        require(set(map(int,keys)) == set(values), dev)
        # Deleting a rank from an even sample selects one of its two central values.
        ranked = sorted(values, key=values.get)
        n = len(ranked)//2
        for i,block in enumerate(ranked):
            check(values[ranked[n if i<n else n-1]],keys[str(block)])
        print(dev, len(keys), 'deletions, range', min(keys.values()), max(keys.values()))
        strata = ref['orderByWorkload']
        require(set(strata) == {k for d,k in order if d==dev}, dev)
        for label, results in sorted(strata.items()):
            require(set(results) == set(order[dev,label]), label)
            for first, group in results.items():
                members = order[dev,label][first]
                require(group['blocks'] == members, (label,first))
                check(middle(values[b] for b in members), group['medianPct'])
                print(label,first,members,group['medianPct'])
    with paired.open(encoding='utf-8-sig',newline='') as stream:
        for r in csv.DictReader(stream):
            v = variances.pop((r['device'],int(r['width']),r['complexity'],r['path']))
            check(middle(v),r['medianDeltaMs2'])
            require(len(v)==int(r['nBlocks']) and sum(x<0 for x in v)==int(r['lower']),r)
    require(not variances,'coverage of paired variance table')
    print('Verified 90 launches, 30 deletions, 16 order cells and 16 variance comparisons.')


if __name__ == '__main__':
    folder = Path(__file__).resolve().parent
    source = Path(sys.argv[1]) if len(sys.argv)>1 else folder.parent/'2026-12-13/DMT2309242_Evidence.zip'
    audit(source, folder.parents[1]/'evidence/2026-12-13-review/block_diagnostics.json',
          folder/'paired_variance.csv')
