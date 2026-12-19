"""Build one portable directory from named public inputs, with no source-tree dependency."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys

from mobile import SHADERS
from study import audit, digest, load, require, save

ROOT=Path(__file__).resolve().parents[1]


def pack(run,crt,out):
    build=run/'build'
    study=ROOT/'evidence/rtx-helmet-01'
    audit(study)
    out.mkdir(parents=True)

    def add(file,rel):
        dest=out/rel
        require(file.is_file() and not file.is_symlink() and not dest.exists(),str(file))
        dest.parent.mkdir(exist_ok=True,parents=True)
        shutil.copyfile(file,dest)

    for name in ['AzureThesisDemo','AzureThesisBenchmark','AzureThesisQualification']:
        add(build/(name+'.exe'),name+'.exe')
    for dll in ['msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll']:
        add(crt/dll,dll)
    for shader in SHADERS:
        name='shaders/'+shader+'.spv'
        add(build/name,name)
        add(run/'arm64'/name,'arm64/'+name)
    for model,key in [('FlightHelmet','helmet'),('Fox','fox')]:
        scene=load(build/f'scenes/{key}.json')
        require(scene['model']==model and digest(build/f'scenes/{key}.scene')==scene['sha256']
                and scene['sha256']==load(ROOT/f'evidence/demo/{key}-scene.json')['sha256'],key)
        require(digest(run/'assets'/model/'LICENSE.md')==scene['inputs']['LICENSE.md'],'license')
        add(run/'assets'/model/'LICENSE.md',f'licenses/{model}.md')
        for ext in ('json','scene'):
            name=f'scenes/{key}.{ext}'
            add(build/name,name)
            if key=='helmet':
                add(run/'arm64'/name,'arm64/'+name)
    for name in ['benchmark','qualification']:
        add(run/'arm64'/name,'arm64/'+name)
    measured=load(study/'plan.json')['inputs']
    changed=[name for name,sha in measured.items() if digest(out/name)!=sha]
    save(out/'build.json',dict(differencesFromRecordedBuild=changed,
        arm64={name:digest(out/'arm64'/name) for name in load(ROOT/'evidence/demo/arm64.json')}))
    for name in ['study','analysis','qualification','audit_experiment','mobile','drift','results']:
        add(ROOT/f'tools/{name}.py',f'tools/{name}.py')
    for batch in ['2026-12-19-pixel7','rtx-helmet-01','helmet-pilot']:
        for file in (ROOT/'evidence'/batch).rglob('*'):
            if file.is_file() and file.suffix in {'.json','.gz','.csv','.py','.ps1','.md'}:
                add(file,file.relative_to(ROOT))
    for rel in ['evidence/2026-11-12-pixel6/formal-plan.json','evidence/demo/drift.svg']:
        add(ROOT/rel,rel)
    for name in ['captures.json','frames.txt','frames.sha256']:
        add(build/'replay'/name,'replay/'+name)
    require(digest(out/'replay/frames.txt')==(out/'replay/frames.sha256').read_text(), 'capture index')
    frames=dict(line.split() for line in (out/'replay/frames.txt').read_text().splitlines())
    require(len(frames)==60,'incomplete captures')
    for key,sha in frames.items():
        require(re.fullmatch('(fox|helmet)-(traditional|subpasses|drlr)-[AC]-[0-4]',key)
                and re.fullmatch('[0-9a-f]{64}',sha),'capture key')
    for sha in set(frames.values()):
        rel=f'replay/{sha}.rgba'
        require(digest(build/rel)==sha,'capture hash')
        add(build/rel,rel)
    subprocess.run([sys.executable,'-B',ROOT/'tools/results.py','--out',out/'results','--pixel7',
                    '--temp',run/'tmp','--previews',run,'--study',study],check=True)
    add(ROOT/'delivery/demo.md','README.md')
    add(ROOT/'tools/verify_package.ps1','verify.ps1')
    for ext in ('mp4','srt'):
        add(run/('demo.'+ext),'demo.'+ext)
    files={p.relative_to(out).as_posix():digest(p) for p in sorted(out.rglob('*')) if p.is_file()}
    save(out/'manifest.json',dict(version=1,files=files))
    print(len(files),'files')


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    for key in ('run','crt','output'):
        parser.add_argument(key,type=Path)
    a=parser.parse_args()
    pack(a.run,a.crt,a.output)
