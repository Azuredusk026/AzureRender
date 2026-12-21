from pathlib import Path
import argparse, csv, gzip, json, sys
from io import StringIO
from collections import Counter, defaultdict
root = Path(__file__).resolve().parent
sys.path.insert(0, str(root.parents[1]/'tools'))
from audit_experiment import sha, key, summarize, PATHS, condition_rows

if not __debug__:
    raise RuntimeError("Assertions required")

parser = argparse.ArgumentParser(description="Verify the archived Pixel 7 measurements.")
parser.add_argument("--output", type=Path, help="Create a new directory for the recalculated tables.")
args = parser.parse_args()

def read(file):
    return json.loads((root/file).read_bytes())

plan = read('plan.json')
for field, file in [('pilot','pilot.json'),('runner','collect.py')]:
    assert plan[field] == sha((root/file).read_bytes())
cap = read('cap.json')['devices'][0]
assert cap['localReadDeviceCreationResult'] == 0 and cap['dynamicRenderingLocalRead']
blocks = plan['blocks']
source = read('../2026-11-12-pixel6/formal-plan.json')
assert blocks == [dict(b,device='pixel7') for b in source['blocks'] if b['device']=='pixel6']
assert len(blocks)==20 and plan['frames']==1000 and plan['warmup']==300
assert plan['settings']==source['settings']
images, files, runs, digests = {}, set(), [], set()
groups = defaultdict(list)
planned = Counter(key(dict(b,path=p)) for b in blocks for p in b['paths'])
assert len(planned)==12 and set(planned.values())=={5}

def check(row,b,path,pilot):
    assert row['accepted'] and row['path']==path
    for side in ('before','after'):
        assert row[side]['thermal']==0 and row[side]['power']==plan['power']
    file=row['raw']
    assert file not in files
    files.add(file)
    data=gzip.decompress((root/file).read_bytes())
    assert sha(data)==row['sha256'] and row['sha256'] not in digests
    digests.add(row['sha256'])
    r=json.loads(data)
    stats=summarize(r)
    assert (r['device'],r['apiVersion'],r['driverVersion'])==(cap['name'],cap['apiVersion'],cap['driverVersion'])
    assert (r['warmup'],stats['gpu']['n'])==((30,60) if pilot else (300,1000))
    assert min(r['gpuMs'])>0 and r['timestampPeriodNs']>0 and r['timestampValidBits']>0
    assert not (r['validationEnabled'] or r['captureEnabled'] or r['presentationWorkMs'])
    assert r['dynamicRenderingLocalReadEnabled']==(path=='drlr')
    item=dict(b,path=path,raw=file,rawSha256=row['sha256'])
    del item['paths']
    assert key(item)[1:]==key(r)[1:]
    assert len(row['image'])==64 and images.setdefault(key(item)[:-1],row['image'])==row['image']
    if not pilot:
        item.update(gpu=stats['gpu'],cpuRecording=stats['cpuRecording'],attachmentModel=stats['traffic'])
        runs.append(item)
        groups[key(item)].append(item)

for row,(b,path) in zip(read('pilot.json'),[(b,p) for b in blocks[:4] for p in b['paths']],strict=True):
    check(row,b,path,True)
assert len(images)==4
index=read('index.json')
for group,b in zip([g for g in index if g['accepted']],blocks,strict=True):
    assert group['block']==b['block'] and set(b['paths'])==set(PATHS)
    for row,path in zip(group['runs'],b['paths'],strict=True):
        check(row,b,path,False)
for group in index:
    if not group['accepted']:
        for row in group['runs']:
            if 'raw' in row:
                assert sha(gzip.decompress((root/row['raw']).read_bytes()))==row['sha256']
                files.add(row['raw'])
assert files=={p.name for p in root.glob('*.json.gz')}
rows=condition_rows(planned,groups,'pixel7',plan)
stream=StringIO()
writer=csv.DictWriter(stream,fieldnames=list(dict.fromkeys(k for row in rows for k in row)),lineterminator='\n')
writer.writeheader()
writer.writerows(rows)
tables = {
    'condition-summary.csv': stream.getvalue(),
    'run-summary.json': json.dumps(runs,indent=2)+'\n',
}
for name, text in tables.items():
    assert (root/name).read_text(encoding='utf-8') == text, name
if args.output:
    args.output.mkdir(parents=True, exist_ok=False)
    for name, text in tables.items():
        (args.output/name).write_text(text, encoding='utf-8', newline='\n')
print(len(runs),'verified')
