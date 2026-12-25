"""Run each reference and the comparison triplet in three or five queue leases."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import time

from character import STUDY, fixed, verify, guard, read, save, check, sha, unpack, evidence

PARTS = {'start':(1,), 'compare':(2,3,4), 'finish':(5,)}


SINGLE = {'start':(1,), 'second':(2,), 'third':(3,), 'fourth':(4,), 'finish':(5,)}


def collect(root,number,phase,gap=0,single=False):
    parts = SINGLE if single else PARTS
    check(phase in parts and not (single and gap), 'phase or cooling option')
    check(1<=number<=12,'block')
    work = root.resolve()/'character'
    fixed.REVIEW = work/'identity.json'
    exe = work/'editor/AzureRender.exe'
    plan = verify(work,exe)
    file = work/'fixed/plan.json'
    check(plan==read(file),'fixed plan')
    key = sha(file)
    spec = plan['blocks'][number-1]
    folder = work/f'block-{number:02}'
    if phase=='start':
        folder.mkdir()
        save(folder/'started.json',dict(started=fixed.utc(),planSha256=key,spec=spec,gap=gap,single=single))
    start = read(folder/'started.json')
    check(start['planSha256']==key and start['spec']==spec and start.get('gap',0)==gap
          and start.get('single',False)==single,'block mismatch')
    positions = parts[phase]
    for name, indices in parts.items():
        if indices[0]>=positions[0]:
            break
        record = read(folder/(name+'.json'))
        check(record['sha256']==sha(Path(__file__)) and record.get('gap',0)==gap,'part identity')
    trials = []
    for pos in range(1,positions[0]):
        trial = unpack(folder/f'p{pos}.json.gz')
        check(trial['position']==pos,'position')
        fixed.verify_trial(trial,plan,spec['sequence'][pos-1])
        trials.append(trial)
    before = guard()
    env = dict(os.environ,VK_LOADER_DRIVERS_SELECT='*nv-vk64*')
    for pos in positions:
        if pos in (3,4) and gap:
            time.sleep(gap)
        path = spec['sequence'][pos-1]
        dest = folder/f'p{pos}'
        check(not dest.exists(),'duplicate launch')
        sensor = fixed.sensor()
        save(folder/f'p{pos}-before.json',sensor)
        subprocess.run([sys.executable,'-B',STUDY/'run.py','pace','--output',dest,'--exe',exe,
                        '--path',str(path),'--frames',str(fixed.FRAMES),'--timeout','300'],env=env,check=True)
        trial = dict(position=pos,before=sensor,after=fixed.sensor(),**evidence.timing(dest))
        trial['run']['rawSha256']['timing.csv'] = sha(dest/'timing.csv')
        save(folder/f'p{pos}.json.gz',trial)
        fixed.verify_trial(trial,plan,path)
        trials.append(trial)
        print('Verified',number,pos,fixed.PATHS[path],flush=True)
    after = guard()
    verify(work,exe)
    save(folder/f'{phase}.json',dict(before=before,after=after,gap=gap,sha256=sha(Path(__file__))))
    if phase=='finish':
        sensors = [read(folder/(k+'.json')) for k in parts]
        check(all(s['sha256']==sha(Path(__file__)) for s in sensors),'orchestrator drift')
        save(folder/'block.json.gz',dict(spec=spec,planSha256=key,trials=trials))
        save(work/f'guard-fixed-{number:02}.json',dict(before=sensors[0]['before'],after=after,parts=sensors))


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('root',type=Path)
    parser.add_argument('number',type=int)
    parser.add_argument('phase',choices=sorted(set(PARTS)|set(SINGLE)))
    parser.add_argument('--single',action='store_true')
    parser.add_argument('--gap',type=int,default=0,choices=[0,15])
    args = parser.parse_args()
    collect(args.root,args.number,args.phase,args.gap,args.single)
