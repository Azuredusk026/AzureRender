import json, hashlib, subprocess, time, gzip, datetime, re, sys
from pathlib import Path
out=Path(__file__).resolve().parent
def sha(data): return hashlib.sha256(data).hexdigest()
def save(name,x): (out/name).write_text(json.dumps(x,indent=2)+'\n')
def now(): return datetime.datetime.now(datetime.timezone.utc).isoformat()
def adb(*a): return subprocess.check_output(['adb','-s',sys.argv[1],*a])
def shell(cmd): return adb('shell',cmd).decode()
def env():
    b=shell('dumpsys battery')
    return dict(utc=now(),thermal=int(re.search(r'Thermal Status: (\d+)',shell('dumpsys thermalservice'))[1]),power=re.findall(r'(?:AC|USB|Wireless) powered: (\w+)',b),temperature=int(re.search(r'temperature: (\d+)',b)[1]))
d='/data/local/tmp/azr-p7-1219'
p=json.loads((out.parent/'2026-11-12-pixel6/formal-plan.json').read_text())
blocks=[dict(b,device='pixel7') for b in p['blocks'] if b['device']=='pixel6']
def run(b,path,name,pilot):
    before=env()
    assert before['power']==power
    if before['thermal']: return dict(before=before,accepted=False)
    w,h,c=b['width'],b['height'],b['complexity']
    n,f=(30,60) if pilot else (300,1000)
    shell(f'cd {d} && ./benchmark --gpu Mali-G710 --shaders {d}/shaders --output {d}/result --path {path} --width {w} --height {h} --complexity {c} --warmup {n} --frames {f}')
    after=env()
    raw=adb('exec-out','cat',d+'/result/run.json')
    file=name+'.json.gz'
    (out/file).write_bytes(gzip.compress(raw,mtime=0))
    r=json.loads(raw)
    image=shell(f'sha256sum {d}/result/image.rgba').split()[0]
    assert after['power']==power and len(r['gpuMs'])==f and min(r['gpuMs'])>0 and r['warmup']==n
    assert not (r['validationEnabled'] or r['captureEnabled'] or r['presentationWorkMs'])
    assert r['dynamicRenderingLocalReadEnabled']==(path=='drlr')
    key=f'{w}-{c}'
    assert images.setdefault(key,image)==image
    print(name,round(sum(r['gpuMs'])/f,3),after,flush=True)
    return dict(before=before,after=after,accepted=after['thermal']==0,raw=file,sha256=sha(raw),image=image,path=path)
def cool():
    while env()['thermal']: time.sleep(20)
if __name__=='__main__':
    assert not (out/'plan.json').exists()
    power=env()['power']
    assert len(power)==3
    images={}
    pilot=[]
    for b in blocks[:4]:
        for path in b['paths']:
            cool()
            row=run(b,path,f"pilot-{b['width']}-{b['complexity']}-{path}",True)
            pilot.append(row)
            save('pilot.json',pilot)
            assert row['accepted']
    assert len(images)==4
    save('plan.json',dict(blocks=blocks,power=power,settings=p['settings'],warmup=300,frames=1000,frozen=now(),pilot=sha((out/'pilot.json').read_bytes()),runner=sha(Path(__file__).read_bytes()),payload=shell(f'cd {d} && sha256sum benchmark qualification shaders/*'),build=shell('getprop ro.build.id').strip()))
    index=[]
    for b in blocks:
        for attempt in range(2):
            cool()
            group=dict(block=b['block'],attempt=attempt,runs=[],accepted=False)
            index.append(group)
            for path in b['paths']:
                row=run(b,path,f"formal-{b['block']:02}-{attempt}-{path}",False)
                group['runs'].append(row)
                save('index.json',index)
                if not row['accepted']: break
            else:
                group['accepted']=True
                save('index.json',index)
                break
        else: raise RuntimeError('repeated thermal gate')
