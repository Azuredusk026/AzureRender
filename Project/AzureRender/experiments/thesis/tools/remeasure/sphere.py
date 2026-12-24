"""Run a fixed, complete five-repeat sphere schedule with two independent hosts."""
import argparse
import ctypes
from datetime import datetime, timezone
from hashlib import sha256
from itertools import permutations, product
import json
import math
import os
from pathlib import Path
import random
import re
import statistics
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from analysis import PATHS, summarize
from qualification import evaluate

SEED = 20261112
DEVICES = ('mi14', 'rtx4060')
WORK = tuple(product((1920, 2560), ('low', 'high')))
PACKAGE = 'org.azure.thesislocal'


def check(ok, label):
    if not ok:
        raise ValueError(label)


def utc():
    return datetime.now(timezone.utc).isoformat()


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def save(file, doc):
    with file.open('x', encoding='utf8') as fp:
        json.dump(doc, fp, ensure_ascii=False, allow_nan=False, indent=1)


def read(file):
    return json.loads(file.read_bytes())


def schedule():
    rng = random.Random(SEED)
    groups = list(product(DEVICES, WORK))
    choices = [rng.sample(list(permutations(PATHS)), 5) for _ in groups]
    blocks = []
    for rep in range(5):
        indices = list(range(len(groups)))
        rng.shuffle(indices)
        for i in indices:
            device, (width, mesh) = groups[i]
            blocks.append(dict(block=len(blocks)+1, repeat=rep+1, device=device,
                               width=width, mesh=mesh, paths=list(choices[i][rep])))
    return blocks


def laptop_state():
    p = (ctypes.c_ubyte*12)()
    check(ctypes.windll.kernel32.GetSystemPowerStatus(p), 'power status')
    keys = ('name,driver_version,temperature.gpu,clocks.gr,power.draw,'
            'clocks_event_reasons.sw_thermal_slowdown,clocks_event_reasons.hw_thermal_slowdown')
    name, driver, temp, clock, watts, sw, hw = subprocess.check_output(
        ['nvidia-smi', '-i', '0', '--query-gpu='+keys, '--format=csv,noheader,nounits'],
        timeout=12, text=True).strip().split(', ')
    return dict(utc=utc(), power=p[0], device=name, driver=driver, temp=int(temp), clock=int(clock),
                watts=watts, sw=sw, hw=hw, ok=p[0]==1 and hw==sw=='Not Active' and int(temp)<86)


class Laptop:
    state = staticmethod(laptop_state)

    def __init__(self, base):
        self.base = base
        self.environment = dict(os.environ, VK_LOADER_LAYERS_DISABLE='~implicit~',
                                VK_LOADER_DRIVERS_SELECT='*nv-vk64*')
        for k in ('VK_INSTANCE_LAYERS', 'VK_LAYER_SETTINGS_PATH'):
            self.environment.pop(k, None)

    def launch(self, output, path, width=0, mesh='', warm=0, count=0):
        if path=='qualification':
            cmd = [self.base/'AzureThesisQualification.exe', output/'cap.json', '--attempt-local-read']
        else:
            cmd = [self.base/'AzureThesisBenchmark.exe','--shaders',self.base/'shaders',
                   '--output',output,'--path',path,'--width',str(width),'--height',str(width*9//16),
                   '--complexity',mesh,'--warmup',str(warm),'--frames',str(count),'--gpu','RTX 4060 Laptop']
        with subprocess.Popen(cmd, env=self.environment, cwd=output) as p:
            try:
                check(p.wait(timeout=150)==0,'desktop process failed')
            finally:
                if p.poll() is None:
                    p.terminate()
        return p.pid


class Phone:
    def __init__(self, adb, serial):
        check(adb and serial, 'explicit Android target required')
        self.adb = [adb, '-s', serial]
        check(self.shell('getprop ro.product.device')=='houji','unexpected target')
        check(self.shell('run-as '+PACKAGE+' pwd').endswith('/'+PACKAGE),'app sandbox')

    def shell(self, command):
        return subprocess.check_output(self.adb+['shell',command], timeout=15, text=True).strip()

    def state(self):
        values = self.shell('dumpsys battery; dumpsys thermalservice | grep "Thermal Status"')
        def number(key):
            return int(re.search(r'(?m)^\s*'+key+r':\s*(\d+)', values)[1])
        temp, thermal, charge = number('temperature')/10, number('Thermal Status'), number('level')
        usb = 'USB powered: true' in values
        return dict(utc=utc(), usb=usb, temp=temp, thermal=thermal, charge=charge,
                    ok=usb and temp<39 and charge>=20 and thermal==0)

    def launch(self, output, path, width=0, mesh='', warm=0, count=0):
        run = 'run-as '+PACKAGE+' '
        job = f'{path} {width} {mesh} {warm} {count}'
        self.shell('am force-stop '+PACKAGE)
        self.shell(run+'mkdir -p files')
        self.shell(run+'rm -f files/request files/running files/partial files/complete files/run.json '
                   'files/cap.json files/image.ppm files/image.rgba')
        self.shell(f"echo '{job}' | {run}tee files/request")
        try:
            start = self.shell('am start -n '+PACKAGE+'/.Study')
            check('Error' not in start, start)
            deadline = time.monotonic()+120
            safety = time.monotonic()+4
            while True:
                time.sleep(.65)
                done = self.shell(run+'cat files/complete 2>/dev/null || true')
                if done:
                    check(done.startswith('OK '),done)
                    break
                check(time.monotonic()<deadline, 'app timeout')
                if time.monotonic()>=safety:
                    state = self.state()
                    check(state['ok'],f'thermal guard {state}')
                    safety = time.monotonic()+4
            files = ['cap.json'] if path=='qualification' else ['run.json','image.rgba']
            for f in files:
                content = subprocess.check_output(self.adb+['exec-out','run-as',PACKAGE,'cat','files/'+f],timeout=30)
                (output/f).write_bytes(content)
            return int(done.split()[1])
        finally:
            self.shell('am force-stop '+PACKAGE)


def verify(raw, device, path, width, mesh, warm, count):
    fields = dict(device=device['name'], driverVersion=device['driverVersion'], apiVersion=device['apiVersion'],
                  width=width,height=width*9//16,complexity=mesh,path=path,warmup=warm,scene='',group='C',
                  triangles=960 if mesh=='low' else 16128, validationEnabled=False, validationErrors=0,
                  captureEnabled=False,presentationWorkMs=[],dynamicRenderingLocalReadEnabled=path=='drlr',
                  storeNormal=True,storeAlbedo=path=='traditional',timestampPeriodNs=device['timestampPeriodNs'])
    for k,v in fields.items():
        check(raw[k]==v if k!='timestampPeriodNs' else math.isclose(raw[k],v,rel_tol=1e-5),f'{k}: {raw[k]} != {v}')
    check(raw['timestampValidBits']>0,'timestamp bits')
    for k in ('gpuMs','cpuRecordingMs'):
        check(len(raw[k])==count and all(math.isfinite(x) and x>0 for x in raw[k]),k)
    return summarize(raw)


def init(root, host, device, build):
    root.mkdir(parents=True,exist_ok=False)
    host.launch(root,'qualification')
    gpu = next(d for d in read(root/'cap.json')['devices']
               if ('Turnip Adreno (TM) 750' if device=='mi14' else 'RTX 4060 Laptop') in d['name'])
    check(evaluate(gpu)['drlr'] and gpu['localReadDeviceCreationResult']==0,'device failed qualification')
    save(root/'gpu.json',gpu)
    print('qualified',gpu['name'],gpu['apiVersion'],flush=True)
    pilot = {}
    for w,m in WORK:
        images = set()
        for path in PATHS:
            row = measure(host,root,gpu,path,w,m,30,60,'pilot-'+str(w)+'-'+m+'-'+path)
            images.add(row['image'])
            pilot[row['name']] = row
        check(len(images)==1,'path image mismatch')
    plan = dict(frozenUtc=utc(),device=device,build=build,seed=SEED,pilot=pilot,blocks=schedule(),
                sampleFrames=1000,warmup=300,protocol='one process per path; reject complete block on guard failure')
    save(root/'plan.json',plan)


def measure(host,root,gpu,path,width,mesh,warm,count,name):
    deadline = time.monotonic()+1200
    while True:
        before = host.state()
        if before['ok'] and (not isinstance(host,Phone) or before['temp']<37.5):
            break
        print('cooldown',before,flush=True)
        check(time.monotonic()<deadline,'cooldown limit')
        time.sleep(25)
    with tempfile.TemporaryDirectory(dir=root) as work:
        tmp = Path(work)
        pid = host.launch(tmp,path,width,mesh,warm,count)
        after = host.state()
        raw = tmp/'run.json'
        im = tmp/'image.rgba'
        check(im.stat().st_size==width*(width*9//16)*4,'image length')
        stats = verify(read(raw),gpu,path,width,mesh,warm,count)
        row = dict(name=name,pid=pid,before=before,after=after,image=digest(im),sha256=digest(raw))
        if warm==30 and path=='traditional':
            (root/f'{width}-{mesh}.rgba').write_bytes(im.read_bytes())
        dest = root/(name+'.json')
        check(not dest.exists(),'would overwrite run')
        raw.rename(dest)
        save(root/(name+'.receipt.json'),row)
        check(after['ok'],f'guard after {after}')
        print(name, pid, round(stats['gpu']['meanMs'],5), row['image'][:12],after['temp'],flush=True)
        return row


def collect(root,host,device,build):
    plan = read(root/'plan.json')
    check(plan['build']==build and plan['device']==device and plan['blocks']==schedule(),'plan changed')
    gpu = read(root/'gpu.json')
    for b in plan['blocks']:
        if b['device']!=device:
            continue
        folder = root/('block-%02d'%b['block'])
        if (folder/'accepted.json').exists():
            continue
        folder.mkdir(exist_ok=True)
        tries = len(list(folder.glob('attempt-*')))
        for trial in range(tries+1,3):
            path = folder/('attempt-%d'%trial)
            path.mkdir()
            rows = []
            try:
                for p in b['paths']:
                    row = measure(host,path,gpu,p,b['width'],b['mesh'],300,1000,p)
                    check(row['image']==plan['pilot'][f"pilot-{b['width']}-{b['mesh']}-{p}"]['image'],'unexpected image')
                    rows.append(row)
                save(folder/'accepted.json',dict(block=b,rows=rows,attempt=trial,plan=digest(root/'plan.json')))
                break
            except Exception as e:
                save(path/'interrupted.json',dict(utc=utc(),error=str(e)))
                if 'guard' not in str(e) or trial==2:
                    raise
                time.sleep(45)
        check((folder/'accepted.json').exists(),'no accepted trial')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('mode', choices=['pilot','collect'])
    parser.add_argument('device', choices=DEVICES)
    parser.add_argument('run',type=Path)
    parser.add_argument('--adb')
    parser.add_argument('--serial')
    args = parser.parse_args()
    base = args.run.resolve()
    phone = args.device=='mi14'
    binary = base/'android/study.apk' if phone else base/'desktop/AzureThesisBenchmark.exe'
    host = Phone(args.adb,args.serial) if phone else Laptop(base/'desktop')
    build = dict(binary=digest(binary),source=digest(Path(__file__)),
                 shaders={s.name:digest(s) for s in (base/'desktop/shaders').glob('*.spv')})
    if phone:
        build['fingerprint'] = host.shell('getprop ro.build.fingerprint')
        build['driverPackage'] = digest(base/'driver.zip')
    fn = init if args.mode=='pilot' else collect
    fn(base/'spheres'/args.device,host,args.device,build)


if __name__=='__main__':
    main()
