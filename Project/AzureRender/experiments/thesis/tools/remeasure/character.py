"""Freeze a fresh editor, then reuse the checked fixed, crossover and walkthrough protocols."""
import argparse
from pathlib import Path
import os
import sys
import subprocess
import shutil
import time

HERE = Path(__file__).resolve().parent
STUDY = HERE.parent / 'npr_study'
sys.path.insert(0, str(STUDY))
import audit, evidence
import fixed_shot as fixed
import fixed_results
import switch_trial as switch
import switch_results
import launch_check
import launch_results
import counter_results
from evidence import check, read, save, sha, unpack, PROJECT
from sphere import laptop_state


def freeze(work, build):
    editor = work/'editor'
    editor.mkdir()
    inputs = [build/'AzureRender.exe', *build.glob('*.dll'), *(build/'shaders').rglob('*.spv')]
    digests = {}
    for file in sorted(inputs):
        key = file.relative_to(build).as_posix()
        dest = editor/key
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(file, dest)
        digests[key] = sha(file)
        check(sha(dest)==digests[key], 'snapshot changed while copying')
    save(editor/'snapshot.json',dict(schemaVersion=1,files=digests))
    identity = dict(files=len(digests),editorSha256=digests['AzureRender.exe'],
        bundleSha256=sha(editor/'snapshot.json'), projectSha256=sha(PROJECT/'project.azureproject'),
        idleSha256=sha(PROJECT/'assets/idle.json'), studySha256=sha(PROJECT/'npr-study.json'),
        settingsSha256=sha(PROJECT/'config/engine-settings.json'),inputsSha256=sha(PROJECT/'inputs.json'),
        levels={f.name:sha(f) for f in sorted((PROJECT/'assets').glob('*.azurelevel'))})
    save(work/'identity.json',dict(identity=identity,created=fixed.utc()))
    verify(work,editor/'AzureRender.exe')


def verify(work, exe):
    plan = fixed.protocol()
    fixed.check_inputs(plan,exe)
    check(plan['identity']==read(work/'identity.json')['identity'],'editor identity')
    return plan


def start(mode,folder,exe,*options):
    env = dict(os.environ,VK_LOADER_DRIVERS_SELECT='*nv-vk64*')
    subprocess.run([sys.executable,'-B',str(STUDY/'run.py'),mode,'--output',str(folder),
                    '--exe',str(exe),'--timeout','320',*map(str,options)],check=True,env=env)


def guard():
    state = laptop_state()
    check(state['ok'],f'power/thermal {state}')
    return state


def collect(work,mode,index,tool):
    work.mkdir(exist_ok=True)
    exe = work/'editor/AzureRender.exe'
    # Bind the archived validators to this new identity and these new plans in this process.
    fixed.REVIEW = work/'identity.json'
    switch.FIXED = switch_results.FIXED = launch_check.FIXED = work/'fixed'
    if mode=='freeze':
        freeze(work,PROJECT.parents[1]/'build/ninja-msvc-release')
        return
    plan = verify(work,exe)
    folder = work/mode
    if mode=='visual':
        for case in ('reference','material','matrix'):
            if not (work/case/'runtime.json').exists():
                if not (work/case).exists():
                    start(case,work/case,exe)
                else:
                    raise ValueError('Incomplete receipt: '+case)
        receipt = dict(material=audit.audit_material(work/'material',work/'reference'),
                       matrix=audit.audit_matrix(work/'matrix'))
        save(work/'visual.json',receipt)
    elif mode=='trace':
        if not (folder/'replay.json').exists():
            start('trace',folder,exe,'--renderdoc',tool)
        replay = read(folder/'replay.json')
        result = audit.audit_trace(replay)
        save(work/'trace.json',result)
        save(work/'replay.json.gz',replay)
        record = evidence.traces(folder,read(exe.parent/'snapshot.json'))
        evidence.verify_trace(record)
        save(work/'vulkan.json.gz',record)
    elif mode=='counters':
        folder.mkdir(exist_ok=True)
        for n in range(1,4):
            case = folder/str(n)
            if not (case/'counters.json').exists():
                subprocess.run([sys.executable,'-B',STUDY/'counters.py','--captures',work/'trace',
                                '--renderdoc',tool,'--output',case],check=True)
        receipt = work/'pipeline'
        receipt.mkdir()
        counter_results.collect(receipt,[folder/str(i) for i in range(1,4)],work/'matrix',work/'vulkan.json.gz')
        counter_results.verify(receipt,work/'vulkan.json.gz')
    elif mode=='prepare':
        for name in ('visual.json','trace.json'):
            check((work/name).exists(),'missing '+name)
        (work/'fixed').mkdir()
        save(work/'fixed/plan.json',plan)
    elif mode=='fixed':
        check(1<=index<=12,'block index')
        before = guard()
        fixed.collect(exe,work/f'block-{index:02}',folder/'plan.json',index)
        save(work/f'guard-fixed-{index:02}.json',dict(before=before,after=guard()))
    elif mode=='fixed-results':
        fixed_results.export(work/'fixed',work)
        fixed_results.verify(work/'fixed')
        (work/'switch').mkdir()
        save(work/'switch/plan.json',switch.plan())
    elif mode=='switch':
        check(1<=index<=6,'switch index')
        before = guard()
        switch.collect(work/f'switch-{index:02}',index,folder/'plan.json',exe)
        save(work/f'guard-switch-{index:02}.json',dict(before=before,after=guard()))
    elif mode=='switch-results':
        switch_results.PLAN = sha(work/'switch/plan.json')
        switch_results.export(work/'switch',work)
        switch_results.verify(work/'switch')
    elif mode in ('live','screen'):
        case = f'{mode}-{index}'
        before = guard()
        launch_check.run(work/case,mode,exe)
        after = guard()
        data = launch_results.record(work/case)
        result = launch_results.assess_replay(data,case,plan['identity'],mode=='screen')
        save(work/(case+'.json.gz'),data)
        save(work/(case+'.json'),dict(before=before,after=after,observed=result))
    verify(work,exe)
    print('verified',mode,index,flush=True)


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('root',type=Path)
    parser.add_argument('mode',choices=['freeze','visual','trace','counters','prepare','fixed',
                                      'fixed-results','switch','switch-results','live','screen'])
    parser.add_argument('--index',type=int,default=1)
    parser.add_argument('--renderdoc',type=Path)
    args = parser.parse_args()
    collect(args.root.resolve()/'character',args.mode,args.index,args.renderdoc)
