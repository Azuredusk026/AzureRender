"""Run a separate synchronisation-validation pass against the frozen desktop binary."""
import argparse
import os
from pathlib import Path
import subprocess

from sphere import PATHS, WORK, check, digest, read, save


def validate(base, layer):
    output = base/'desktop-validation'
    output.mkdir()
    empty = output/'implicit'
    empty.mkdir()
    env = {k:v for k,v in os.environ.items() if not k.startswith(('VK_LAYER_', 'VK_LOADER_', 'VK_INSTANCE_'))}
    env.update(VK_IMPLICIT_LAYER_PATH=str(empty), VK_LAYER_PATH=str(layer))
    plan = read(base/'spheres/rtx4060/plan.json')
    exe = base/'desktop/AzureThesisBenchmark.exe'
    check(digest(exe)==plan['build']['binary'],'binary drift')
    reports = []
    for w,mesh in WORK:
        for path in PATHS:
            name = f'{w}-{mesh}-{path}'
            dest = output/name
            proc = subprocess.run([exe,'--shaders',base/'desktop/shaders','--output',dest,
                     '--width',str(w),'--height',str(w*9//16),'--complexity',mesh,'--path',path,
                     '--gpu','RTX 4060 Laptop','--validation','--warmup','1','--frames','2'],
                     env=env,cwd=output,capture_output=True,timeout=30)
            (output/(name+'.log')).write_bytes(proc.stdout+proc.stderr)
            if proc.returncode:
                print(proc.stderr.decode(errors='replace'))
                proc.check_returncode()
            raw = read(dest/'run.json')
            sha = digest(dest/'image.rgba')
            check(sha==plan['pilot']['pilot-'+name]['image'] and raw['validationEnabled'] and
                  raw['synchronizationValidation'] and raw['validationErrors']==raw['validationWarnings']==0
                  and 'RTX 4060 Laptop' in raw['device'],'diagnostic failure')
            reports.append(dict(name=name,sha256=sha,errors=raw['validationErrors'],warnings=raw['validationWarnings']))
            print(name,sha[:12],flush=True)
    save(output/'verified.json',reports)


if __name__=='__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('root',type=Path)
    parser.add_argument('layer',type=Path)
    args = parser.parse_args()
    validate(args.root.resolve(),args.layer.resolve())
