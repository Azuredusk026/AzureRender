"""Offline identity, draw, image, timing, order and walkthrough checks for the new evidence."""
from argparse import ArgumentParser
from pathlib import Path
from statistics import median
import csv
import json

from character import (audit, check, counter_results, evidence, fixed_results, launch_results,
                       read, sha, switch_results, unpack)


def boundary(row,device):
    check(row['ok'] and row['power']==1 and row['device']==device and row['driver']=='595.79'
          and row['hw']==row['sw']=='Not Active' and row['temp']<86,'boundary state')


def check_visual(folder,include_images):
    binding = read(folder/'identity.json')['identity']
    snapshot = folder/'editor/snapshot.json'
    files = read(snapshot)['files']
    check(sha(snapshot)==binding['bundleSha256'] and files['AzureRender.exe']==binding['editorSha256']
          and len(files)==binding['files'],'editor bundle')
    scene = read(folder/'visual.json')
    matrix = scene['matrix']
    check(len(scene['material']['comparison'])==3 and
          all(v['mismatchedPixels']==0 and v['referenceSha256']==v['actualSha256']
              for v in scene['material']['comparison']),'material mismatch')
    cases = matrix['cases']
    check(len(cases)==12 and {(v['layer'],v['outline']) for v in cases}==
          {(i,s) for i in range(6) for s in [True,False]},'layer coverage')
    check(all(v['crossPathMismatches']==[0,0] and v['driftMismatches']==[0,0,0] for v in cases)
          and matrix['outlineChangedPixels']>0,'visual matrix')
    if include_images:
        for label,summary in [('material',audit.audit_material(folder/'material',folder/'reference')),
                              ('matrix',audit.audit_matrix(folder/'matrix'))]:
            check(json.loads(json.dumps(summary))==scene[label],label)
    trace = unpack(folder/'vulkan.json.gz')
    evidence.verify_trace(trace)
    check(all(files[name]==digest for digest,paths in trace['programs'].items() for name in paths),
          'captured program identity')
    for key in ('editorSha256','bundleSha256','levels','inputsSha256'):
        check(trace['run'][key]==binding[key],'capture source')
    check(json.loads(json.dumps(audit.audit_trace(trace['replay'])))==read(folder/'trace.json'),'draw table')
    counters = counter_results.verify(folder/'pipeline',folder/'vulkan.json.gz')
    check(len(counters['attempts'])==3,'counter attempts')
    print('Checked 36 layer/path/outline combinations and nine counter replays.')
    return binding


def fixed_diagnostics(runs):
    """Keep the complete result and a descriptive subset with all five boundaries below 86 C."""
    per_block = {}
    for r in runs:
        per_block.setdefault(int(r['block']), []).append(r)
    check(sorted(per_block)==list(range(1,13)), 'fixed block IDs')
    excluded = []
    hot = 0
    differences = {k:[] for k in ('localGpu', 'frameGpu', 'cpuRecording')}
    shares = {code:[] for code in 'TSD'}
    for number, rows in per_block.items():
        check([int(r['position']) for r in rows]==[1,2,3,4,5], 'fixed positions')
        group = {r['path']:r for r in rows if r['role']=='comparison'}
        check(sorted(group)==sorted(shares) and all(x['role']=='reference' for x in (rows[0],rows[4])),
              'comparisons or references')
        for code, r in group.items():
            shares[code].append(100*float(r['localGpu_mean'])/float(r['frameGpu_mean']))
        count = sum(max(int(r[side+'_tempC']) for side in ('before','after'))>=86 for r in rows)
        hot += count
        if count:
            excluded.append(number)
        else:
            for k, values in differences.items():
                values.append(float(group['D'][k+'_mean'])-float(group['S'][k+'_mean']))
    medians = {k:median(v) if v else None for k,v in differences.items()}
    return dict(medianLocalSharePercent={k:median(v) for k,v in shares.items()},
                largeLocalDrift=sum(abs(float(v['localGpu_driftPercent']))>10 for v in runs),
                hotBoundaryRuns=hot, excludedInSensitivityOnly=excluded, remainingBlocks=12-len(excluded),
                remainingDRLRMinusSubpasses=medians)


def inspect_fixed(folder,binding):
    fixed = folder/'fixed'
    plan = read(fixed/'plan.json')
    check(plan['identity']==binding and sha(folder/'identity.json')==plan['reviewSha256'],'fixed inputs')
    report = fixed_results.verify(fixed)
    check(report['measuredFrames']==60000,'fixed frames')
    with (fixed/'runs.csv').open(encoding='utf8',newline='') as stream:
        runs = list(csv.DictReader(stream))
    for i in range(1,13):
        guard = read(folder/f'guard-fixed-{i:02}.json')
        entries = unpack(fixed/f'block-{i:02}.json.gz')['trials']
        parts = guard.get('parts',[])
        if parts:
            check(len(parts) in (3,5) and len({part['sha256'] for part in parts})==1 and
                  parts[0]['before']==guard['before'] and parts[-1]['after']==guard['after'],
                  'fixed part count and binding')
        spans = [(1,1),(2,4),(5,5)] if len(parts)==3 else [(j,j) for j in range(1,len(parts)+1)]
        for q,first,last in [(guard,1,5),*((row,a,b) for row,(a,b) in zip(parts,spans,strict=True))]:
            for side in ('before','after'):
                boundary(q[side],plan['gpu'])
            check(q['before']['utc']<=entries[first-1]['before']['utc'] and
                  entries[last-1]['after']['utc']<=q['after']['utc'],'fixed boundary time')
    diagnostic = fixed_diagnostics(runs)
    print('Checked 12 blocks and 60000 measured frames.',diagnostic)
    return diagnostic


def inspect_switch(folder,binding):
    root = folder/'switch'
    switch_results.FIXED = folder/'fixed'
    switch_results.PLAN = sha(root/'plan.json')
    plan = read(root/'plan.json')
    check(plan['identity']==binding,'interleaved identity')
    switch_results.verify(root)
    report = read(root/'results.json')
    check(report['measuredFrames']==34560,'switch frames')
    for row in report['launches']:
        guard = read(folder/f"guard-switch-{row['launch']:02}.json")
        for side in ('before','after'):
            boundary(guard[side],'NVIDIA GeForce RTX 4060 Laptop GPU')
        check(guard['before']['utc']<=row['before']['utc'] and row['after']['utc']<=guard['after']['utc'],
              'switch boundary time')
    print('Checked six launches and 34560 measured frames.')


def inspect_live(folder,binding):
    last = ''
    for number in [1,2]:
        for mode in ['live','screen']:
            tag = f'{mode}-{number}'
            item = read(folder/(tag+'.json'))
            data = unpack(folder/(tag+'.json.gz'))
            check(data['receipt'] and data['receipt']['entry']=='direct','editor entry')
            findings = launch_results.assess_replay(data,tag,binding,mode=='screen')
            check(item['observed']==json.loads(json.dumps(findings)) and findings['host']['count']==7199,'walkthrough')
            for side in ('before','after'):
                boundary(item[side],'NVIDIA GeForce RTX 4060 Laptop GPU')
            check(last<item['before']['utc']<=data['receipt']['startedUtc']<=item['after']['utc'],'session order')
            last = item['after']['utc']
            print(tag,'checked',findings['presses'],'clicks,',findings['gpu']['count'],'frames')


def verify(folder,images=False):
    binding = check_visual(folder,images)
    diagnostic = inspect_fixed(folder,binding)
    if (folder/'fixed/diagnostics.json').is_file():
        check(read(folder/'fixed/diagnostics.json')==diagnostic,'thermal subset')
    inspect_switch(folder,binding)
    inspect_live(folder,binding)


if __name__=='__main__':
    parser = ArgumentParser()
    parser.add_argument('folder',type=Path)
    parser.add_argument('--images',action='store_true')
    args = parser.parse_args()
    verify(args.folder,args.images)
