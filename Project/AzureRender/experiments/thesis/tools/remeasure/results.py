"""Verify process-level evidence and recompute the entire sphere study without a GPU."""
import argparse
from collections import Counter
from pathlib import Path
from statistics import mean, median, variance
from math import sqrt
import sys

from sphere import DEVICES, SEED, PATHS, WORK, check, digest, evaluate, read, save, schedule, verify
HERE = Path(__file__).resolve().parents[2]
sys.path.insert(0,str(HERE/'evidence/2026-12-22-schedule'))
import resample as rs

PAIRS = [(1,0),(2,0),(2,1)]
LABELS = ('S/T','D/T','D/S')
LOADS = [f'{w*9//16}p {mesh}' for w,mesh in WORK]


def read_blocks(root, device):
    root = root/device
    plan = read(root/'plan.json')
    gpu = read(root/'gpu.json')
    check(gpu in read(root/'cap.json')['devices'] and evaluate(gpu)['drlr'] and
          gpu['localReadDeviceCreationResult']==0,'local read qualification')
    expected = {'mi14':'Turnip Adreno (TM) 750','rtx4060':'NVIDIA GeForce RTX 4060 Laptop GPU'}
    check(gpu['name']==expected[device] and plan['seed']==SEED,'device or seed')
    check(plan['blocks']==schedule() and plan['device']==device and plan['sampleFrames']==1000
          and plan['warmup']==300,'frozen plan')
    images = {}
    for w,mesh in WORK:
        key = f'{w}-{mesh}'
        for p in PATHS:
            name = f'pilot-{key}-{p}'
            row = plan['pilot'][name]
            file = root/(name+'.json')
            check(row==read(root/(name+'.receipt.json')) and row['name']==name,'pilot receipt')
            check(digest(file)==row['sha256'] and row['before']['ok'] and row['after']['ok'],'pilot')
            verify(read(file),gpu,p,w,mesh,30,60)
            if key in images:
                check(images[key]==row['image'],'pilot mismatch')
            images[key] = row['image']
    check(len(set(images.values()))==4,'indistinct pilot images')
    blocks,records = [],[]
    fingerprints = set()
    last = plan['frozenUtc']
    for b in [b for b in plan['blocks'] if b['device']==device]:
        folder = root/('block-%02d'%b['block'])
        a = read(folder/'accepted.json')
        check(a['attempt'] in (1,2) and all((folder/f'attempt-{index}/interrupted.json').is_file()
              for index in range(1,a['attempt'])),'missing interruption record')
        check(a['plan']==digest(root/'plan.json') and a['block']==b and len(a['rows'])==3,'block')
        vals = {}
        load = LOADS[WORK.index((b['width'],b['mesh']))]
        for k,row in zip(b['paths'],a['rows'],strict=True):
            trial = folder/('attempt-%d'%a['attempt'])
            file = trial/(k+'.json')
            check(row==read(trial/(k+'.receipt.json')) and row['sha256']==digest(file)
                  and row['sha256'] not in fingerprints and row['name']==k,'run integrity')
            fingerprints.add(row['sha256'])
            check(row['before']['utc']>=last and row['before']['utc']<row['after']['utc'],'run order')
            last = row['after']['utc']
            for state in [row['before'],row['after']]:
                check(state['ok'],'thermal failure')
                if device=='mi14':
                    check(state['usb'] and state['temp']<39 and state['charge']>=20 and not state['thermal'],'handset')
                else:
                    check(state['power']==1 and state['sw']==state['hw']=='Not Active' and state['temp']<86,'laptop')
            check(row['image']==images[f"{b['width']}-{b['mesh']}"],'formal image mismatch')
            raw = read(file)
            check(raw['measurementScope']=='gbuffer-through-contour; readback-excluded'
                  and raw['validationWarnings']==0 and not raw['synchronizationValidation'],'run flags')
            s = verify(raw,gpu,k,b['width'],b['mesh'],300,1000)
            v = raw['gpuMs']
            metrics = (s['gpu']['meanMs'], s['gpu']['p95Ms'], s['cpuRecording']['meanMs'],
                       s['gpu']['varianceMs2'], sqrt(variance(v))/mean(v), mean(v[:200]), mean(v[-200:]))
            vals[k] = metrics
            records.append(dict(block=b['block'],repeat=b['repeat'],load=load,path=k,pid=row['pid'],
                metrics=metrics,drift=100*(metrics[-1]/metrics[-2]-1),sha256=row['sha256'],image=row['image'],
                start=row['before']['utc'],end=row['after']['utc'],
                temp=[row['before']['temp'],row['after']['temp']]))
        blocks.append(rs.evidence.Block(b['block'],device,load,b['repeat'],tuple(b['paths']),
                                        tuple(vals[k] for k in PATHS)))
    check(len(blocks)==20 and len(fingerprints)==60 and len({x['pid'] for x in records})==60,'launch count')
    return blocks,records


def describe(xs):
    return dict(n=len(xs),med=median(xs),lo=min(xs),hi=max(xs),lower=sum(x<0 for x in xs))


def paired(blocks,a,b,m=0):
    d = [r.runs[a][m]-r.runs[b][m] for r in blocks]
    ratios = [r.percent(a,b,m) for r in blocks]
    return dict(delta=describe(d),pct=describe(ratios))


def rank_pair(blocks, metric, a, b):
    # Subtract at a common decimal precision to discard binary round-off only.
    from collections import defaultdict
    differences = [round(x.runs[a][metric]-x.runs[b][metric],12) for x in blocks]
    absolute = sorted(abs(v) for v in differences if v)
    check(len(absolute)==len(blocks),'zero difference requires a separate design check')
    # Twice the average of the tied one-based rank positions.
    ranks = {v:2*absolute.index(v)+absolute.count(v)+1 for v in set(absolute)}
    signed = [ranks[abs(x)]*(1 if x>0 else -1) for x in differences]
    cells = defaultdict(int)
    for x,r in zip(blocks,signed):
        cells[x.load,x.order.index(PATHS[3-a-b])] += r
    observed = abs(sum(signed))
    def tail(scores):
        states = Counter({0:1})
        for x in scores:
            step = Counter()
            for y,w in states.items():
                step[y+x] += w
                step[y-x] += w
            states = step
        return sum(w for t,w in states.items() if abs(t)>=observed),sum(states.values())
    extreme,n = tail(signed)
    t,total = tail(cells.values())
    weights = sum(abs(x) for x in signed)
    entry = dict(statistic=(weights-observed)/4, effect=sum(signed)/weights, independentP=extreme/n,
                 tail=t, assignments=total, ties=len(absolute)-len(set(absolute)))
    if not entry['ties']:
        ref = rs.paired(blocks,metric,(a,b))
        check(all(entry[key]==value for key,value in ref.items()),'signed rank reference')
    return entry



def within(blocks,records):
    result = dict(n=len(blocks),runs=records,drift=sum(abs(r['drift'])>10 for r in records),
                  loads={},contrasts={},windows=[],omnibus=[],pairwise=[])
    for load in LOADS:
        group = [x for x in blocks if x.load==load]
        check(len(group)==5 and len(set(x.order for x in group))==5,'path orders')
        item = dict(medians=[[median(x.runs[i][m] for x in group) for m in range(5)] for i in range(3)])
        for label,(a,b) in zip(LABELS,PAIRS):
            item[label] = [paired(group,a,b,m) for m in range(5)]
        result['loads'][load] = item
    for label,(a,b) in zip(LABELS,PAIRS):
        earlier = [x for x in blocks if x.order.index(PATHS[a]) < x.order.index(PATHS[b])]
        later = [x for x in blocks if x not in earlier]
        leave = [median(y.percent(a,b) for y in blocks if y!=x) for x in blocks]
        result['contrasts'][label] = dict(overall=[paired(blocks,a,b,m) for m in range(5)],
            balanced=paired([x for x in blocks if x.repeat<=3],a,b)['pct'],
            earlier=paired(earlier,a,b)['pct'],later=paired(later,a,b)['pct'],loo=describe(leave))
    for x in blocks:
        first, last = x.percent(2,1,5), x.percent(2,1,6)
        result['windows'].append(dict(block=x.number,load=x.load,early=first,late=last,flip=first*last<0))
    for m in range(4):
        q,w,p = rs.friedman([tuple(r[m] for r in b.runs) for b in blocks])
        ob = rs.omnibus(blocks,m)
        check(q==ob['statistic'] and p==ob['independentP'],'omnibus')
        result['omnibus'].append(dict(metric=m,concordance=w,**ob))
        family = []
        for a,b in PAIRS:
            changes = [x.runs[a][m]-x.runs[b][m] for x in blocks]
            entry = rank_pair(blocks,m,a,b)
            family.append(dict(metric=m,pair=[a,b],median=median(changes),**entry))
        result['pairwise'].append(rs.adjust(family))
    rs.adjust(result['omnibus'])
    return result


def compute(root):
    check(read(root/'mi14/plan.json')['build']['shaders']==read(root/'rtx4060/plan.json')['build']['shaders'],
          'SPIR-V mismatch')
    check(read(root/'mi14/plan.json')['build']['source']==read(root/'rtx4060/plan.json')['build']['source'],
          'collector mismatch')
    sets = {}
    out = {}
    for dev in DEVICES:
        blocks, records = read_blocks(root,dev)
        sets[dev] = blocks
        out[dev] = within(blocks,records)
    cross = []
    for label,(a,b) in zip(LABELS,PAIRS):
        values = [[x.percent(a,b) for x in sets[d]] for d in DEVICES]
        u,e,p = rs.mann_whitney(*values)
        cells = [rs.mann_whitney(*[[x.percent(a,b) for x in sets[d] if x.load==load] for d in DEVICES])[1]
                 for load in LOADS]
        cross.append(dict(contrast=label,medians=list(map(median,values)),u=u,effect=e,p=p,
                          cells=cells,equalWeight=mean(cells)))
    for row,p in zip(cross,rs.holm([x['p'] for x in cross])):
        row['adjusted'] = p
    out['cross'] = cross
    return out


if __name__=='__main__':
    import json
    parser = argparse.ArgumentParser()
    parser.add_argument('root',type=Path)
    args = parser.parse_args()
    result = compute(args.root)
    file = args.root/'results.json'
    if not file.exists():
        save(file,result)
    check(json.loads(json.dumps(result))==read(file),'summary drift')
    print(result['cross'])
