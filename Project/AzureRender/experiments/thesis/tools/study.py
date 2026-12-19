"""Version 2 Flight Helmet runs. All comparisons use independent processes."""
import argparse
import ctypes
import hashlib
import itertools
import json
import math
from pathlib import Path
import random
import statistics as st
import subprocess
import tempfile
import time

from qualification import evaluate

PATHS = ('traditional', 'subpasses', 'drlr')
SIZES = ((1920, 1080), (2560, 1440))
REFERENCE = ['traditional', 'C', 1920, 1080]
WARMUP, FRAMES = 300, 1000


def require(test, message):
    if not test:
        raise ValueError(message)


def save(file, data):
    tmp = file.with_suffix('.partial')
    tmp.write_text(json.dumps(data, indent=2, allow_nan=False) + '\n', encoding='utf8')
    tmp.replace(file)


def load(file):
    return json.loads(file.read_bytes())


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def inputs(build, phone):
    files = ['benchmark', 'qualification'] if phone else ['AzureThesisBenchmark.exe', 'AzureThesisQualification.exe']
    files += ['scenes/helmet.scene', 'scenes/helmet.json']
    files.extend(sorted('shaders/' + f.name for f in (build/'shaders').glob('*.spv')))
    hashes = {f: digest(build/f) for f in files}
    require(hashes['scenes/helmet.scene'] == load(build/'scenes/helmet.json')['sha256'], 'scene digest')
    return hashes


class Desktop:
    def __init__(self, build, root):
        self.build, self.root = build, root

    def prepare(self):
        cap = self.root / 'qualification.json'
        subprocess.run([self.build/'AzureThesisQualification', cap, '--attempt-local-read'], check=True)
        return next(d for d in load(cap)['devices'] if 'NVIDIA' in d['name'])

    def env(self):
        power = (ctypes.c_ubyte * 12)()
        require(ctypes.windll.kernel32.GetSystemPowerStatus(power), 'power unavailable')
        line = subprocess.check_output(['nvidia-smi', '-i', '0',
            '--query-gpu=name,temperature.gpu,clocks.gr,power.draw,pstate',
            '--format=csv,noheader,nounits'], text=True, timeout=10)
        name, temp, clock, watts, state = line.strip().split(', ')
        return dict(device=name, temperature=int(temp), clock=int(clock), watts=watts,
                    state=state, power=['battery', 'AC'][power[0]], thermal=None)

    def run(self, path, group, width, height, warmup, frames, output):
        cmd = [self.build/'AzureThesisBenchmark', '--scene', self.build/'scenes/helmet.scene',
               '--shaders', self.build/'shaders', '--output', output, '--path', path, '--group', group,
               '--width', width, '--height', height, '--warmup', warmup, '--frames', frames]
        subprocess.run(list(map(str, cmd)), check=True, timeout=120)


def measure(host, root, spec, name, start, warmup=WARMUP, frames=FRAMES):
    before = host.env()
    elapsed = time.time() - start
    raw = root/'raw'/f'{name}.json'
    require(not raw.exists(), 'independent run already exists')
    with tempfile.TemporaryDirectory(dir=root) as work:
        target = Path(work)/'frame'
        host.run(*spec, warmup, frames, target)
        after = host.env()
        image = target/'image.rgba'
        require(image.stat().st_size == spec[2]*spec[3]*4, 'image extent')
        (target/'run.json').replace(raw)
        return dict(id=name, spec=spec, before=before, after=after, elapsed=elapsed,
                    sha256=digest(raw), image=digest(image))


def checked(root, run, device, warmup=WARMUP, frames=FRAMES):
    path, g, w, h = run['spec']
    raw = root/'raw'/(run['id']+'.json')
    require(digest(raw) == run['sha256'], 'raw digest')
    r = load(raw)
    n = frames + warmup
    expected = dict(schemaVersion=2, device=device['name'], driverVersion=device['driverVersion'],
        apiVersion=device['apiVersion'], path=path, group=g, width=w, height=h, scene='helmet',
        triangles=93986, batches=5, pose=0, view=0, warmup=warmup, geometryDraws=n*5,
        toonDraws=n, contourDraws=n*(g in 'CD'), nextSubpassCalls=n*(path=='subpasses'),
        beginRenderingCalls=n*(path=='drlr'), validationEnabled=False, validationErrors=0,
        dynamicRenderingLocalReadEnabled=path=='drlr', presentationWorkMs=[], captureEnabled=False,
        storeNormal=path=='traditional' or g!='A', storeAlbedo=path=='traditional' or g=='D')
    for k, v in expected.items():
        require(r[k] == v, f"{run['id']} {k} mismatch")
    for key in ('gpuMs', 'cpuRecordingMs'):
        require(len(r[key]) == frames and all(math.isfinite(x) and x>0 for x in r[key]), key)
    return r


def pilot(host, root, build, phone):
    (root/'raw').mkdir(parents=True)
    device = host.prepare()
    tex = next(f for f in device['formats'] if f['name']=='texture')
    require(evaluate(device)['drlr'] and device['localReadDeviceCreationResult']==0 and
            tex['supported'] and tex['layers']>=5 and min(tex['maxWidth'], tex['maxHeight'])>=1024,
            'DRLR or texture unavailable')
    start = time.time()
    rows, images, diffs = [], {}, []
    for w,h in SIZES:
        for path in PATHS:
            prev = {}
            for g in ('AC' if path==PATHS[0] else 'ABCD'):
                row = measure(host, root, [path,g,w,h], f'{w}-{path}-{g}', start, 30, 60)
                raw = checked(root, row, device, 30, 60)
                key = str(w)+('A' if g in 'AB' else 'C')
                require(images.setdefault(key, row['image']) == row['image'], 'visual mismatch')
                if g in 'BD':
                    ignore = {'group','cpuRecordingMs','gpuMs'}
                    delta = [k for k in raw if k not in ignore and raw[k]!=prev[k]]
                    require(delta==['storeNormal' if g=='B' else 'storeAlbedo'], 'uncontrolled change')
                    diffs.append(dict(pair=prev['group']+g, path=path, width=w, changed=delta))
                prev = raw
                rows.append(row)
    refs = []
    for i in range(9):
        row = measure(host, root, REFERENCE, f'pilot-{i}', start)
        raw = checked(root, row, device)
        require(row['image']==images['1920C'], 'reference image')
        row['mean'] = st.mean(raw['gpuMs'])
        refs.append(row)
        print(i, row['mean'], row['after'], flush=True)
    data = dict(version=2, device=device, inputs=inputs(build,phone), samples=refs,
                short=rows, images=images, differences=diffs, phone=phone)
    save(root/'pilot.json', data)
    return data

def schedule(seed, rounds):
    rng = random.Random(seed)
    main, diagnostics = [], []
    for rnd in range(1, rounds+1):
        items = [(w,h,p) for w,h in SIZES for p in itertools.permutations(PATHS)]
        rng.shuffle(items)
        counts = {w: 0 for w,_ in SIZES}
        for w,h,p in items:
            order = 'AC' if counts[w]%2 == 0 else 'CA'
            counts[w] += 1
            main.append(dict(kind='main', round=rnd,
                             specs=[[path,g,w,h] for g in order for path in p]))
        pairs = [dict(kind='diagnostic', round=rnd, specs=[[path,g,w,h] for g in order])
                 for w,h in SIZES for path in PATHS[1:] for order in ('AB','BA','CD','DC')]
        rng.shuffle(pairs)
        diagnostics.extend(pairs)
    ref = dict(kind='reference', round=0, specs=[REFERENCE])
    mid = len(main)//2
    return [ref]+main[:mid]+[ref]+main[mid:]+diagnostics+[ref]


def freeze(source, root, seed=20261219):
    data = load(source/'pilot.json')
    refs = data['samples']
    require(len(refs)==9 and len(data['short'])==20, 'pilot incomplete')
    for run in data['short']+refs:
        raw = checked(source,run,data['device'], *([30,60] if run in data['short'] else []))
        if run in refs:
            require(run['mean']==st.mean(raw['gpuMs']), 'pilot mean')
    values = [s['mean'] for s in refs]
    center = st.median(values)
    noise = st.stdev([b-a for a,b in zip(values[::2],values[1::2])])
    threshold = max(.01, .025*center)
    rounds = max(1, math.ceil((2.8*noise/threshold)**2/6))
    require(rounds<=5 and (max(values)-min(values))/center < .10, 'unstable pilot')
    plan = dict(version=2, batch=root.name, seed=seed, rounds=rounds, warmup=WARMUP, frames=FRAMES,
        inputs=data['inputs'], phone=data['phone'], pilot=digest(source/'pilot.json'),
        device=data['device'], images=data['images'], power=refs[-1]['after']['power'],
        reference=center, noiseMs=noise, meaningfulMs=threshold,
        maxTemperature=45 if data['phone'] else 82, retries=1, recoverySeconds=10,
        tolerance=max(.05,3*(max(values)-min(values))/center),
        blocks=schedule(seed,rounds), counters=dict(available=False,reason='No calibrated external memory counter session'))
    (root/'raw').mkdir(parents=True)
    save(root/'plan.json', plan)
    save(root/'index.json',dict(plan=digest(root/'plan.json'), start=time.time(), attempts=[]))
    print('frozen',rounds,center,noise,threshold,plan['tolerance'])


def reasons(plan, block, rows):
    errors = []
    for row in rows:
        for side in ('before','after'):
            env = row[side]
            if env['power']!=plan['power'] or env.get('thermal') not in (0,None) or not (
                    env.get('temperature') is not None and 0<env['temperature']<=plan['maxTemperature']):
                errors.append(row['id']+' '+side+' power/thermal')
        if block['kind']=='reference' and abs(row['mean']/plan['reference']-1)>plan['tolerance']:
            errors.append(row['id']+' reference drift')
    return errors


def collect(host, build, root):
    plan = load(root/'plan.json')
    index = load(root/'index.json')
    require(index['plan']==digest(root/'plan.json'), 'frozen plan changed')
    require(inputs(build,plan['phone'])==plan['inputs'], 'build changed')
    require(host.prepare()==plan['device'], 'device changed')
    attempts = index['attempts']
    for i,block in enumerate(plan['blocks']):
        previous = [a for a in attempts if a['block']==i]
        if previous and previous[-1].get('accepted'):
            continue
        if previous and 'accepted' not in previous[-1]:
            previous[-1].update(accepted=False, errors=['interrupted'])
            save(root/'index.json',index)
        for n in range(len(previous),plan['retries']+1):
            if n:
                time.sleep(plan['recoverySeconds'])
            rows = []
            attempt = dict(block=i, retry=n, rows=rows)
            attempts.append(attempt)
            save(root/'index.json',index)
            for pos,spec in enumerate(block['specs'],1):
                uid = f'{i:03}-{n}-{pos}'
                row = measure(host,root,spec,uid,index['start'])
                raw = checked(root,row,plan['device'])
                row.update(position=pos,mean=st.mean(raw['gpuMs']))
                rows.append(row)
                save(root/'index.json',index)
            errors = reasons(plan,block,rows)
            attempt.update(accepted=not errors, errors=errors)
            save(root/'index.json',index)
            print(i,n,errors,flush=True)
            if not errors:
                break
        else:
            raise RuntimeError(f'block {i} retry limit reached')
    save(root/'seal.json', dict(index=digest(root/'index.json'), plan=index['plan']))

def pairings(rows, block, i):
    by_key = {(r['spec'][0], r['spec'][1]): r for r in rows}
    if block['kind']=='main':
        for group in 'AC':
            for a,b in itertools.combinations(PATHS,2):
                yield point(by_key[a,group], by_key[b,group], i, group, a, b)
    elif block['kind']=='diagnostic':
        a,b = sorted(rows, key=lambda r:r['spec'][1])
        path = a['spec'][0]
        g,h = a['spec'][1],b['spec'][1]
        yield point(a,b,i,g+h,path+' '+g,path+' '+h)


def point(a,b,i,g,left,right):
    ms = a['mean'] - b['mean']
    return dict(block=i,group=g,width=a['spec'][2],height=a['spec'][3],left=a['id'],right=b['id'],
                baseline=left,variant=right,ms=ms,percent=100*ms/a['mean'],budget60Percent=6*ms,
                varianceDelta=a['variance']-b['variance'])


def interval(values):
    rng = random.Random(61219)
    means = sorted(st.mean(rng.choices(values,k=len(values))) for _ in range(2000))
    return dict(n=len(values),mean=st.mean(values),low=means[49],high=means[1949])


def audit(root):
    plan, index, seal = [load(root/(n+'.json')) for n in ('plan','index','seal')]
    require(seal['plan']==index['plan']==digest(root/'plan.json') and
            seal['index']==digest(root/'index.json'), 'frozen digest')
    blocks = schedule(plan['seed'],plan['rounds'])
    require(plan['version']==2 and blocks==plan['blocks'] and plan['frames']==FRAMES and
            plan['warmup']==WARMUP and plan['rounds'] in range(1,6), 'plan schema or order')
    pairs, refs, all_pairs, excluded = [], [], [], []
    runs, seen = {}, set()
    device = plan['device']
    i = retry = 0
    for attempt in index['attempts']:
        require(i<len(blocks) and (attempt['block'],attempt['retry'])==(i,retry) and retry<=plan['retries'],
                'missing, duplicated or reordered block')
        block, rows = blocks[i], attempt['rows']
        interrupted = attempt['errors']==['interrupted']
        require(len(rows)<=len(block['specs']) if interrupted else len(rows)==len(block['specs']), 'run count')
        for pos,(row,spec) in enumerate(zip(rows,block['specs']),1):
            uid = f'{i:03}-{retry}-{pos}'
            require(row['id']==uid and row['position']==pos and row['spec']==spec and
                    row['sha256'] not in seen, 'wrong position or duplicated run')
            seen.add(row['sha256'])
            raw = checked(root,row,device)
            for side in ('before','after'):
                require(row[side].get('device',device['name'])==device['name'], 'environment device')
            key = str(spec[2])+('A' if spec[1] in 'AB' else 'C')
            require(row['image']==plan['images'][key], 'image mismatch')
            gpu = raw['gpuMs']
            require(row['mean']==st.mean(gpu), 'mean mismatch')
            row.update(variance=st.variance(gpu), p95=sorted(gpu)[math.ceil(.95*len(gpu))-1],
                       cpu=st.mean(raw['cpuRecordingMs']),accepted=attempt['accepted'])
            runs[uid]=row
        errors = ['interrupted'] if interrupted else reasons(plan,block,rows)
        require(attempt['errors']==errors and attempt['accepted']==(not errors), 'environment decision')
        points = [] if interrupted else list(pairings(rows,block,i))
        all_pairs.extend(points)
        if errors:
            excluded.append(attempt)
            retry += 1
        else:
            if block['kind']=='reference':
                refs.append(rows[0]['mean'])
            pairs.extend(points)
            i += 1
            retry = 0
    require(i==len(blocks) and len(refs)==3 and set(runs)=={p.stem for p in (root/'raw').glob('*.json')},
            'incomplete or unindexed run')
    drift=(max(refs)-min(refs))/plan['reference']
    require(drift <= plan['tolerance'], 'start/mid/end drift exceeds limit')
    groups, savings, interaction = {}, {}, {}
    for p in pairs:
        key=f"{p['width']} {p['baseline']} vs {p['variant']}"
        groups.setdefault(key+' '+p['group'],[]).append(p['ms'])
        if p['group'] in ('A','C') and p['baseline']=='traditional':
            savings.setdefault((key,p['block']),{})[p['group']]=p['ms']
    for (key,block),v in savings.items():
        interaction.setdefault(key,[]).append(dict(block=block,ms=v['C']-v['A']))
    for key,points in interaction.items():
        groups[key+' C-A']=[p['ms'] for p in points]
    return dict(batch=plan['batch'],device=device['name'],drift=drift,references=refs,
                pairs=pairs,allPairs=all_pairs,excluded=excluded,runs=runs,interaction=interaction,
                formula='left mean - right mean (ms)', intervals={k:interval(v) for k,v in groups.items()})


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('action', choices=['pilot','freeze','collect','audit'])
    parser.add_argument('root',type=Path)
    parser.add_argument('--build',type=Path)
    parser.add_argument('--pilot',type=Path)
    parser.add_argument('--serial')
    a = parser.parse_args()
    if a.action=='freeze':
        freeze(a.pilot,a.root)
    elif a.action=='audit':
        result=audit(a.root)
        save(a.root/'pairs.json', result)
        print(len(result['pairs']), result['references'], result['drift'])
    else:
        if a.serial:
            from mobile import Mobile
            host=Mobile(a.serial,a.build)
        else:
            host=Desktop(a.build,a.root)
        try:
            if a.action=='pilot':
                pilot(host,a.root,a.build,bool(a.serial))
            else:
                collect(host,a.build,a.root)
        finally:
            if a.serial:
                host.close()


if __name__=='__main__':
    main()
