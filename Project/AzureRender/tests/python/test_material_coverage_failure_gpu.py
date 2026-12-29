"""Reject incomplete coverage program families and verify Vulkan cleanup."""
import engine_paths
import argparse,hashlib,json,os,re,subprocess,sys
from contextlib import ExitStack
from pathlib import Path
from test_material_coverage_gpu import prepare,write
from gpu_capture_batch import ordered_captures
from gpu_capture_prefix import digest, state


FAMILIES = {'main':'mesh','snapshot':'character_snapshot_depth','mask':'outline_mask','outline':'outline_view_scaled','outline-depth':'outline_depth','shadow':'shadow'}


def definition(player, output, backend, family):
    base = FAMILIES[family]
    name = backend + '-' + family
    folder = output / name
    project = folder / 'project/project.azureproject'
    suffix = ('_bindless' if backend == 'indexed' else '') + '_coverage.frag.spv'
    missingNames = [base + suffix] + (['mesh_object' + suffix] if family == 'main' else [])
    command=[str(player),'--project',str(project),'--width','128','--height','128','--capture-frames','1','--fixed-frame-step','--qa-camera','scene','--qa-light','scene','--capture-dir',str(folder/'frames')]
    if backend=='fixed':command+=['--disable-bindless','--disable-compute-skinning','--disable-parallel-recording']
    return name, folder, missingNames, command


def validate(spec, exit_code, expected_validation):
    name, folder, missingNames, command = spec
    assert not any((folder / 'resources/shaders').iterdir()), name
    text=(folder/'player.log').read_text(errors='replace');validation='Validation layer: enabled' in text
    selectedMissing=next((missing for missing in missingNames if missing in text),None)
    assert exit_code!=0 and selectedMissing,name
    if expected_validation!='any':assert validation==(expected_validation=='enabled'),name
    assert not re.search(r'VUID-|Validation (?:Error|Warning)|SYNC-HAZARD|\[validation error\]|leaked objects',text),name
    assert 'Allocator after unload: buffers=0 images=0' in text,name
    assert not list((folder/'frames').glob('frame_*.png')),name
    artifacts = {p.relative_to(folder).as_posix(): digest(p) for p in (folder / 'project').rglob('*') if p.is_file()}
    artifacts['player.log'] = digest(folder / 'player.log')
    assert 'project/project.azureproject' in artifacts
    return dict(artifacts=artifacts, name=name,status='passed',command=command,exitCode=exit_code,missingPrograms=missingNames,selectedMissingProgram=selectedMissing,validationEnabled=validation,frames=0,allocatorAfterUnload=dict(buffers=0,images=0))


def capture(job):
    player, output, backend, family, expected_validation = job
    spec = definition(player, output, backend, family)
    name, folder, missingNames, command = spec
    folder.mkdir()
    startup=None
    if hasattr(subprocess,'STARTUPINFO'):startup=subprocess.STARTUPINFO();startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0
    shaders=folder/'resources/shaders';shaders.mkdir(parents=True);assert all((player.parent/'shaders'/missing).is_file() for missing in missingNames)
    with ExitStack() as links:
        for source in (player.parent/'shaders').glob('*.spv'):
            if source.name not in missingNames:
                linked=shaders/source.name
                os.link(source,linked)
                links.callback(linked.unlink)
        project=prepare(folder/'project','hair-shell','independent','red',0)
        assert project == Path(command[2])
        assert {p.name for p in shaders.iterdir()} == {p.name for p in (player.parent/'shaders').glob('*.spv')} - set(missingNames)
        env=os.environ.copy();env.setdefault('DOTNET_ROOT','D:/Tools/dotnet9');env['AZURERENDER_RESOURCE_ROOT']=str(shaders.parent)
        print('START missing program',name,flush=True)
        with (folder/'player.log').open('wb') as log:result=subprocess.run(command,cwd=folder,env=env,startupinfo=startup,stdout=log,stderr=log,timeout=180)
    return validate(spec, result.returncode, expected_validation)


def verify_batches(receipts, inputs, player, expected_validation):
    rows = {}
    for path, pin in receipts:
        summary = Path(path)
        assert summary.is_absolute() and summary.name == 'summary.json' and digest(summary) == pin
        batch = json.loads(summary.read_text(encoding='utf8'))
        assert batch['status'] == 'passed' and batch['inputs'] == inputs and batch['families']
        assert batch['programSha256'] == digest(player) and batch['toolSha256'] == digest(Path(__file__))
        pairs = [(b, f) for b in ('indexed', 'fixed') for f in batch['families']]
        for (backend, family), saved in zip(pairs, batch['cases'], strict=True):
            spec = definition(player, summary.parent, backend, family)
            assert spec[0] not in rows
            row = validate(spec, saved['exitCode'], expected_validation)
            assert row == saved, spec[0]
            rows[spec[0]] = row
    assert set(rows) == set(inputs['plan'])
    return [rows[name] for name in inputs['plan']]


def run(player, output, expected_validation='any', selected=None):
    output.mkdir(parents=True, exist_ok=False)
    families = list(FAMILIES)
    plan = [b + '-' + f for b in ('indexed', 'fixed') for f in families]
    receipts = os.getenv('AZURE_COVERAGE_FAILURE_RECEIPTS')
    if selected:
        assert not receipts and set(selected) <= set(families)
        families = [f for f in families if f in selected]
    workers = int(os.environ.get('AZURE_COVERAGE_FAILURE_CAPTURE_WORKERS', '1'))
    if workers not in (1, 2):
        raise ValueError('Use one or two coverage failure workers')
    inputs = state(player, __file__, plan, dict(validation=expected_validation)) if selected or receipts else None
    report = dict(status='running', programSha256=digest(player), toolSha256=digest(Path(__file__)),
                  families=families, inputs=inputs, cases=[])
    try:
        if receipts:
            report['cases'] = verify_batches(json.loads(receipts), inputs, player, expected_validation)
        else:
            jobs = ((player, output, b, f, expected_validation)
                    for b in ('indexed', 'fixed') for f in families)
            for result in ordered_captures(jobs, capture, workers):
                report['cases'].append(result)
        assert len(report['cases']) == 2 * len(families)
        assert digest(player) == report['programSha256']
        if inputs:
            assert inputs == state(player, __file__, plan, dict(validation=expected_validation))
        report['status'] = 'passed'
    finally:
        if report['status'] == 'running':
            report['status'] = 'failed'
        write(output / 'summary.json', report)


if __name__=='__main__':
    parser=argparse.ArgumentParser(__doc__);parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path);parser.add_argument('--expected-validation',choices=['any','enabled','disabled'],default='any');parser.add_argument('--case',action='append');args=parser.parse_args()
    root=engine_paths.ROOT;task=None
    if args.output is None:
        shaders=args.executable.resolve().parent/'shaders'
        planned_bytes=sum(p.stat().st_size for p in shaders.glob('*.spv'))+64*1024*1024
        task=Path(subprocess.check_output([sys.executable,str(root/'tools/cli/maintenance/artifact_cleanup.py'),
            '--new-run','material-coverage-failure','--planned-bytes',str(planned_bytes)],cwd=root,text=True).strip())
        args.output=task/'captures'
    try:run(args.executable.resolve(),args.output.resolve(),args.expected_validation,args.case)
    finally:
        if task:subprocess.run([sys.executable,str(root/'tools/cli/maintenance/artifact_cleanup.py'),'--finish',str(task)],cwd=root,check=True)
