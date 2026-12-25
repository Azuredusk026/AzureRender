"""Replay one original capture per queue allocation. Keep capture and replay receipts separate."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

TOOLS = Path(__file__).resolve().parents[1]/'npr_study'
sys.path.insert(0,str(TOOLS))
from run import startup
import evidence
import counter_results
from evidence import read, save, sha, check
from audit import audit_trace


def execute(root, tool, index):
    trace = root/'trace'
    capture = read(trace/'capture.json')
    check(capture['status']=='passed','capture not complete')
    item = capture['captures'][(index-1)%3]
    source = trace/item['file']
    check(source.parent==trace and sha(source)==item['sha256'], 'source mismatch')
    out = root/f'replay-{index:02}'
    out.mkdir()
    args = {'output':str(out)}
    if index<=3:
        args.update(operation='replay',files=[str(source)])
        key = 'AZURE_NPR_REVIEW_REQUEST'
        script = TOOLS/'renderdoc_worker.py'
        receipt = out/'replay.json'
    else:
        args.update(files=[dict(path=str(source),sha256=item['sha256'])],nvperfSha256=None,combined=False)
        key = 'AZURE_NPR_COUNTER_REQUEST'
        script = TOOLS/'counters.py'
        receipt = out/'counters.json'
    req = out/'request.json'
    req.write_text(json.dumps(args),encoding='utf8')
    env = dict(os.environ,VK_LOADER_LAYERS_DISABLE='~implicit~')
    env.pop('VK_INSTANCE_LAYERS',None)
    env[key] = str(req)
    with (out/'worker.log').open('w') as f:
        proc = subprocess.run([tool,'--python',script],cwd=out,env=env,stdout=f,stderr=subprocess.STDOUT,
                              startupinfo=startup(True),timeout=135)
    result = read(receipt)
    check(not proc.returncode and result['status']=='passed',result.get('error','RenderDoc failed'))
    check(result['version']==capture['version'] and len(result['traces'])==1 and
          result['traces'][0]['sha256']==item['sha256'],'replay identity')
    print(index,item['file'],result['status'],flush=True)


def join(root):
    trace = root/'trace'
    capture = read(trace/'capture.json')
    def merge(start,file):
        rows = [read(root/f'replay-{i:02}'/file) for i in range(start,start+3)]
        check(all(r['status']=='passed' and r['version']==capture['version'] and len(r['traces'])==1
                  for r in rows),'replay failure')
        combined = [r['traces'][0] for r in rows]
        check([f['sha256'] for f in combined]==[t['sha256'] for t in capture['captures']],'order')
        return dict(status='passed',version=capture['version'],traces=combined)
    merged = merge(1,'replay.json')
    run = read(trace/'run.json')
    runtime = read(trace/'runtime.json')
    identity = read(root/'identity.json')['identity']
    check(not runtime['editorWorkspace']['uiErrors'] and runtime['nprStudy']['active'],'runtime')
    check(all(run[k]==identity[k] for k in ('editorSha256','bundleSha256','levels','inputsSha256')),'identity')
    bundle = read(root/'editor/snapshot.json')
    programs = {}
    for row in merged['traces']:
        for call in row['beforeMaterials']+row['materials']+row['stages']:
            for name in ('vertexSha256','fragmentSha256'):
                if call.get(name):
                    programs[call[name]] = [k for k,v in bundle['files'].items() if v==call[name]]
    check(all(programs.values()),'shader origin')
    record = dict(run={k:v for k,v in run.items() if k!='command'},captures=capture['captures'],
                  programs=programs,replay=merged,source='separate full replay jobs after capture')
    evidence.verify_trace(record)
    summary = audit_trace(merged)
    save(root/'vulkan.json.gz',record)
    save(root/'trace.json',summary)


def counters(root):
    dirs = []
    for start in (4,7,10):
        items = [read(root/f'replay-{i:02}'/'counters.json') for i in range(start,start+3)]
        check(all(x['status']=='passed' and len(x['traces'])==1 for x in items),'counter job failed')
        dest = root/f'counters-{start}'
        dest.mkdir()
        save(dest/'counters.json',dict(status='passed',version=items[0]['version'],
            traces=[x['traces'][0] for x in items],nvperfSha256=None))
        dirs.append(dest)
    out = root/'pipeline'
    out.mkdir()
    counter_results.collect(out,dirs,root/'matrix',root/'vulkan.json.gz')
    counter_results.verify(out,root/'vulkan.json.gz')


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('run',type=Path)
    parser.add_argument('tool',type=Path)
    parser.add_argument('index',type=int,choices=range(14))
    args=parser.parse_args()
    work=args.run.resolve()/'character'
    if args.index==0:
        join(work)
    elif args.index==13:
        counters(work)
    else:
        execute(work,args.tool,args.index)
