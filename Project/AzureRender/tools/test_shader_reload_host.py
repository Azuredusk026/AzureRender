"""Verify source recovery and owned compiler shutdown through the editor host."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import sys
import tempfile
import time

from create_playable_project import create
from test_devtools_host import find_window
from test_validation_protocol import exchange
from validation_endpoint import wait_for_endpoint


def host_command(executable, folder):
    project = folder / 'Project with spaces'
    reload_file = folder / 'reload.json'
    endpoint_file = folder / 'endpoint.json'
    runtime = folder / 'runtime.json'
    command = [str(executable), '--editor-project', str(project / 'project.azureproject'),
               '--editor-close-policy', 'save', '--width', '960', '--height', '540',
               '--fixed-frame-step', '--resource-root', str(folder),
               '--shader-reload', str(reload_file), '--validation-token-env',
               'AZURE_SHADER_HOST_TOKEN', '--validation-endpoint', str(endpoint_file),
               '--runtime-report', str(runtime)]
    return command


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def tree(root):
    return {path.relative_to(root).as_posix(): digest(path)
            for path in root.rglob('*') if path.is_file()}


def inputs(executable, config):
    descriptor = json.loads(config.read_bytes())
    binary = Path(descriptor['binaryRoot'])
    outputs = {program['output']: digest(binary / program['output'])
               for program in descriptor['programs']}
    assert len(outputs) == len(descriptor['programs']) > 0
    root = Path(__file__).resolve().parents[1]
    files = [Path(__file__).resolve(), executable, config, Path(descriptor['compiler']),
             Path(sys.executable), *[Path(sys.modules[fn.__module__].__file__).resolve()
                                     for fn in (create, find_window, exchange, wait_for_endpoint)]]
    environment = {key: os.environ.get(key) for key in (
        'VK_LOADER_DRIVERS_SELECT', 'VK_INSTANCE_LAYERS', 'VK_DRIVER_FILES',
        'AZURERENDER_RESOURCE_ROOT', 'AZURERENDER_RECORDING_MODE')}
    return dict(files={str(path): digest(path) for path in files}, binaries=outputs,
                shaders=tree(root / 'shaders'), environment=environment)


def validate_exploration(proof, executable, config, folder):
    assert proof['inputs'] == inputs(executable, config)
    assert proof['artifacts'] == tree(folder)
    case = proof['result']
    assert case['workflow'] == 'exploration' and case['status'] == 'passed'
    assert case['command'] == host_command(executable, folder)
    assert proof['exitCode'] == 0 and case['outputBytesExact']
    assert proof['candidate'] == proof['inputs']['binaries']
    assert case['programs'] == len(proof['candidate'])
    descriptor = json.loads(config.read_bytes())
    descriptor.update(sourceRoot=str(folder / 'source'), scratchRoot=str(folder / 'candidates'),
                      pollIntervalMs=50)
    assert descriptor == json.loads((folder / 'reload.json').read_bytes())
    rows = json.loads((folder / 'operations.json').read_bytes())
    assert all(row['response']['passed'] for row in rows)
    waits = [(row['fields']['name'], row['fields']['equals']) for row in rows
             if row['op'] == 'wait-until']
    assert waits == [('developer.shaderState', state) for state in ('Error', 'Idle', 'Cancelled')] + [
        ('engine.screenshots', 1)]
    edits = [row['fields']['commandId'] for row in rows if row['op'] == 'edit']
    assert edits == ['developer.shader-rebuild', 'developer.shader-cancel', 'developer.shader-rebuild']
    generations = [json.loads(row['response']['value'])['shaderGeneration'] for row in rows
                   if row['op'] == 'query' and row['fields']['name'] == 'developer.status']
    baseline, failed, active, cancelled = generations
    assert failed == baseline < active == cancelled == case['activeGeneration']
    assert (folder / 'captures/shader-recovered.png').stat().st_size > 0
    assert not json.loads((folder / 'runtime.json').read_bytes())['editorWorkspace']['uiErrors']
    logs = ''.join((folder / name).read_text(encoding='utf-8') for name in ('stdout.log', 'stderr.log'))
    assert 'Allocator after unload: buffers=0 images=0' in logs
    assert not any(marker in logs.lower() for marker in ('vuid-', 'validation error', 'sync-hazard'))
    return case


def run(executable, config, output, workflow, proof=None):
    engine = Path(__file__).resolve().parents[1]
    folder = output / workflow
    folder.mkdir(parents=True)
    project = folder / 'Project with spaces'
    if workflow == 'exploration':
        create(project)
    else:
        shutil.copytree(engine / 'assets_public/scene_inspector', project,
                        ignore=shutil.ignore_patterns('.azure'))
    source = folder / 'source'
    shutil.copytree(engine / 'shaders', source)
    descriptor = json.loads(config.read_bytes())
    descriptor.update(sourceRoot=str(source), scratchRoot=str(folder / 'candidates'),
                      pollIntervalMs=50)
    reload_file = folder / 'reload.json'
    reload_file.write_text(json.dumps(descriptor), encoding='utf-8')
    token = secrets.token_hex(32)
    env = dict(os.environ, AZURE_SHADER_HOST_TOKEN=token,
               AZURERENDER_EDITOR_CONFIG=str(folder / 'config'), VK_LAYER_VALIDATE_SYNC='1')
    endpoint_file = folder / 'endpoint.json'
    runtime = folder / 'runtime.json'
    command = host_command(executable, folder)
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    evidence = []
    timings = {}
    with (folder / 'stdout.log').open('w', encoding='utf-8') as stdout, \
            (folder / 'stderr.log').open('w', encoding='utf-8') as stderr:
        process = subprocess.Popen(command, cwd=folder, env=env, stdout=stdout,
                                   stderr=stderr, startupinfo=startup)
        try:
            endpoint = wait_for_endpoint(endpoint_file, process, 45)

            def call(op, **fields):
                response = exchange(endpoint, token, dict(op=op, **fields))
                evidence.append(dict(op=op, fields=fields, response=response))
                assert response['passed'], response
                return response.get('value')

            def state():
                return json.loads(call('query', name='developer.status'))

            def wait(value):
                start = time.monotonic()
                call('wait-until', name='developer.shaderState', equals=value, timeoutMs=60000)
                timings[value] = time.monotonic() - start

            def edit(command_id):
                version = json.loads(call('query', name='document.version'))
                return call('edit', requestId='shader-' + str(len(evidence)),
                            commandId=command_id, parameters={}, baseVersion=version)

            call('wait-frames', frames=5, timeoutMs=10000)
            baseline = state()['shaderGeneration']
            path = source / 'mesh.frag'
            valid = path.read_bytes()
            path.write_bytes(valid + b'\ninvalid shader syntax\n')
            wait('Error')
            assert state()['shaderGeneration'] == baseline
            path.write_bytes(valid + b'\n// accepted source dependency\n')
            wait('Idle')
            accepted = state()['shaderGeneration']
            assert accepted > baseline
            candidate = folder / 'candidates' / str(accepted) / 'binary'
            for program in descriptor['programs']:
                assert (candidate / program['output']).read_bytes() == \
                    (Path(descriptor['binaryRoot']) / program['output']).read_bytes(), program
            if proof is not None:
                proof['candidate'] = {program['output']: digest(candidate / program['output'])
                                      for program in descriptor['programs']}
            edit('developer.shader-rebuild')
            edit('developer.shader-cancel')
            wait('Cancelled')
            assert state()['shaderGeneration'] == accepted
            call('screenshot', label='shader-recovered')
            call('wait-until', name='engine.screenshots', equals=1, timeoutMs=10000)
            edit('developer.shader-rebuild')
            window = find_window(process.pid)
            assert window
            user = ctypes.windll.user32
            user.PostMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint,
                                         ctypes.c_size_t, ctypes.c_ssize_t]
            user.PostMessageW(window, 0x0010, 0, 0)
            process.wait(timeout=120)
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
            (folder / 'operations.json').write_text(json.dumps(evidence, indent=2), encoding='utf-8')
    logs = (folder / 'stdout.log').read_text(encoding='utf-8') + \
        (folder / 'stderr.log').read_text(encoding='utf-8')
    if proof is not None:
        proof["exitCode"] = process.returncode
    assert process.returncode == 0, logs[-4000:]
    assert not any(v in logs.lower() for v in ['vuid-', 'validation error', 'sync-hazard'])
    assert 'Allocator after unload: buffers=0 images=0' in logs
    assert not json.loads(runtime.read_bytes())['editorWorkspace']['uiErrors']
    return dict(workflow=workflow, status='passed', programs=len(descriptor['programs']),
                activeGeneration=accepted, outputBytesExact=True, timings=timings,
                physicalKeyboardMouse='not performed', command=command)


def workflows(executable, config, output):
    stage = os.environ.get('AZURE_SHADER_HOST_STAGE', '')
    location = os.environ.get('AZURE_SHADER_HOST_PROOF')
    expected = os.environ.get('AZURE_SHADER_HOST_SHA256')
    if not stage:
        assert location is None and expected is None
        return [run(executable, config, output, name) for name in ('exploration', 'inspector')]
    if stage == 'exploration':
        assert location is None and expected is None
        folder = output / 'exploration'
        receipt = output / 'exploration.json'
        assert not folder.exists() and not receipt.exists()
        proof = dict(inputs=inputs(executable, config))
        proof['result'] = run(executable, config, output, 'exploration', proof)
        proof['artifacts'] = tree(folder)
        validate_exploration(proof, executable, config, folder)
        with receipt.open('x', encoding='utf-8') as stream:
            json.dump(proof, stream, indent=2)
        return None
    if stage != 'verify' or not location or not expected:
        raise ValueError('Incomplete shader host stage or proof')
    path = Path(location).resolve(strict=True)
    raw = path.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == expected
    proof = json.loads(raw)
    folder = path.parent / 'exploration'
    first = validate_exploration(proof, executable, config, folder)
    second = run(executable, config, output, 'inspector')
    assert digest(path) == expected
    validate_exploration(proof, executable, config, folder)
    return [first, second]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--config', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='azure shader host ') as temporary:
        output = args.output.resolve() if args.output else Path(temporary)
        if os.environ.get('AZURE_SHADER_HOST_STAGE') == 'exploration' and not args.output:
            parser.error('The exploration stage requires --output')
        cases = workflows(args.executable.resolve(), args.config.resolve(), output)
        if cases is None:
            print('Exploration proof:', output / 'exploration.json')
            sys.exit(0)
        result = dict(status='passed', cases=cases)
        (output / 'results.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
        print(json.dumps(result))
