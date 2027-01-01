"""Exercise development services through production edits in two projects."""
import engine_paths
import argparse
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
import ctypes
from ctypes import wintypes
from PIL import Image
from create_playable_project import create
from validation_endpoint import exchange
from validation_endpoint import wait_for_endpoint


def find_window(pid):
    windows=[]
    callback=ctypes.WINFUNCTYPE(wintypes.BOOL,wintypes.HWND,wintypes.LPARAM)
    @callback
    def visit(hwnd,_):
        owner=wintypes.DWORD()
        ctypes.windll.user32.GetWindowThreadProcessId(hwnd,ctypes.byref(owner))
        title=ctypes.create_unicode_buffer(256)
        ctypes.windll.user32.GetWindowTextW(hwnd,title,256)
        if owner.value==pid and title.value.endswith('Azure Studio'): windows.append(hwnd)
        return True
    ctypes.windll.user32.EnumWindows(visit,0)
    return windows[0] if windows else None


def host_command(executable, folder):
    project = folder / 'Project with spaces'
    descriptor = folder / 'reload.json'
    endpoint_file = folder / 'endpoint.json'
    runtime = folder / 'runtime.json'
    return [str(executable), '--editor-close-policy', 'save', '--editor-project', str(project / 'project.azureproject'),
        '--width', '1920', '--height', '1080', '--fixed-frame-step',
        '--resource-root', str(folder), '--shader-reload', str(descriptor),
        '--validation-token-env', 'AZURE_DEVTOOLS_TEST_TOKEN', '--validation-endpoint', str(endpoint_file),
        '--runtime-report', str(runtime)]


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
    root = engine_paths.ROOT
    files = [Path(__file__).resolve(), executable, config, Path(descriptor['compiler']),
             Path(sys.executable), *[Path(sys.modules[fn.__module__].__file__).resolve()
                                     for fn in (create, Image.open, exchange, wait_for_endpoint)]]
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
    assert case['synchronizationValidation'] and proof['exitCode'] == 0
    assert proof['command'] == host_command(executable, folder)
    assert proof['candidate'] == proof['inputs']['binaries']
    descriptor = json.loads(config.read_bytes())
    descriptor.update(sourceRoot=str(folder / 'shader sources'), scratchRoot=str(folder / 'shader candidates'),
                      pollIntervalMs=50)
    assert descriptor == json.loads((folder / 'reload.json').read_bytes())
    rows = json.loads((folder / 'control-results.json').read_bytes())
    assert len(rows) == case['operations']
    rejected = [row['fields']['commandId'] for row in rows if not row['response']['passed']]
    assert rejected == (['preview.create'] + ['preview.request'] * 3 + ['preview.release',
                        'preview.inspect', 'preview.release'] + ['preview.inspect'] * 4)
    waits = [(row['fields']['name'], row['fields']['equals']) for row in rows
             if row['op'] == 'wait-until']
    assert waits == [('developer.shaderState', state) for state in ('Error', 'Idle', 'Cancelled')] + [
        ('engine.screenshots', 1)]
    edits = [row['fields']['commandId'] for row in rows if row['op'] == 'edit'
             and row['fields']['commandId'].startswith('developer.shader-')]
    assert edits == ['developer.shader-rebuild', 'developer.shader-cancel', 'developer.shader-rebuild']
    generations = [json.loads(row['response']['value'])['shaderGeneration'] for row in rows
                   if row['op'] == 'query' and row['fields']['name'] == 'developer.status']
    baseline, failed, active, cancelled = generations[-4:]
    assert failed == baseline < active == cancelled == case['shaderGeneration']
    for name in ('asset-thumbnail.png', 'independent-camera.png', 'r7-editor-exploration.png'):
        with Image.open(folder / 'captures' / name) as image:
            image.verify()
    assert not json.loads((folder / 'runtime.json').read_bytes())['editorWorkspace']['uiErrors']
    logs = ''.join((folder / name).read_text(encoding='utf-8') for name in ('stdout.log', 'stderr.log'))
    assert 'Allocator after unload: buffers=0 images=0' in logs
    assert not any(marker in logs.lower() for marker in ('vuid-', 'validation error', 'sync-hazard', 'hazard detected'))
    return case


def run(executable, output, workflow, config, proof=None):
    root = engine_paths.ROOT
    folder = output / workflow
    folder.mkdir(parents=True)
    project = folder / 'Project with spaces'
    if workflow == 'exploration':
        create(project)
    else:
        shutil.copytree(root / 'assets_public/scene_inspector', project, ignore=shutil.ignore_patterns('.azure'))
    source = folder / 'shader sources'
    shutil.copytree(root / 'shaders', source)
    options = json.loads(config.read_text(encoding='utf-8'))
    options.update(sourceRoot=str(source), scratchRoot=str(folder / 'shader candidates'), pollIntervalMs=50)
    descriptor = folder / 'reload.json'
    descriptor.write_text(json.dumps(options), encoding='utf-8')
    endpoint_file, runtime = folder / 'endpoint.json', folder / 'runtime.json'
    token = secrets.token_hex(32)
    env = dict(os.environ, AZURE_DEVTOOLS_TEST_TOKEN=token, AZURERENDER_EDITOR_CONFIG=str(folder / 'config'),
               VK_LAYER_VALIDATE_SYNC='1')
    stdout = (folder / 'stdout.log').open('w', encoding='utf-8')
    stderr = (folder / 'stderr.log').open('w', encoding='utf-8')
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    command = host_command(executable, folder)
    process = subprocess.Popen(command, cwd=folder, env=env, stdout=stdout, stderr=stderr, startupinfo=startup)
    evidence = []
    try:
        endpoint = wait_for_endpoint(endpoint_file, process, 45)
        def call(op, passed=True, **fields):
            response = exchange(endpoint, token, dict(op=op, **fields))
            evidence.append(dict(op=op, fields=fields, response=response))
            assert response['passed'] == passed, response
            return response.get('value')
        def edit(command, passed=True, **parameters):
            base = json.loads(call('query', name='document.version'))
            result = call('edit', passed=passed, requestId='devtools-' + str(len(evidence)),
                          commandId=command, parameters=parameters, baseVersion=base)
            return result['value'] if passed else None
        def frames(count=8):
            call('wait-frames', frames=count, timeoutMs=10000)
        def click(target):
            call('input', event=dict(action='click', target=target)); frames()
        def status():
            return json.loads(call('query', name='developer.status'))
        def set_asset_grid(enabled):
            workspace = json.loads(call('query', name='editor.workspace'))
            if 'assets.grid' not in workspace['widgets']:
                assert workspace['panels']['assets']['open'], workspace['panels']['assets']
                click('tab.assets')
                workspace = json.loads(call('query', name='editor.workspace'))
            if 'assets.expand' in workspace['widgets']:
                click('assets.expand')
                workspace = json.loads(call('query', name='editor.workspace'))
            assert 'assets.grid' in workspace['widgets'], workspace['panels']['assets']
            if workspace['contentView']['grid'] != enabled:
                click('assets.grid')
            updated = json.loads(call('query', name='editor.workspace'))
            assert 'assets.grid' in updated['widgets'] and updated['contentView']['grid'] == enabled
        frames(15)
        original = call('query', name='document.version')
        handles = [edit('preview.create', renderer=name, extent=[192,128])['handle']
                   for name in ('character','sample','blackhole')]
        frames()
        views = [edit('preview.inspect', handle=handle) for handle in handles]
        assert len({view['colorImage'] for view in views}) == 3
        assert all(view['renderCount'] == 1 for view in views)
        edit('preview.create', passed=False, renderer='sample')
        edit('preview.capture', handle=handles[0], label='independent-camera')
        assert Image.open(folder / 'captures/independent-camera.png').size == (192,128)
        edit('preview.resize', handle=handles[0], extent=[320,180]);frames()
        assert edit('preview.inspect', handle=handles[0])['extent'] == [320,180]
        edit('preview.request', handle=handles[2]);frames()
        assert edit('preview.inspect', handle=handles[2])['renderCount'] == 2
        for handle in handles:
            edit('preview.release', handle=handle)
            edit('preview.request', passed=False, handle=handle)
        frames()
        # The Project grid and tools share the same thumbnail operation.
        set_asset_grid(True);frames(20)
        current = status()
        thumbnails = current['thumbnails']
        assert thumbnails and len(thumbnails) <= 2, current
        # A published handle can still be compiling its first frame. Test
        # reuse of the displayed image, keeping the original handle and all
        # command, render count and refresh assertions.
        expected = {row['asset']: row['handle'] for row in thumbnails}
        ready_by = time.monotonic() + 45
        while not all(row['view']['renderCount'] for row in thumbnails):
            assert time.monotonic() < ready_by and not any(row['error'] for row in thumbnails), thumbnails
            frames(12)
            thumbnails = status()['thumbnails']
            assert {row['asset']: row['handle'] for row in thumbnails} == expected
        # UUID sorting does not identify a particular geometry or material.
        # The foreground mask below belongs to the declared public guide fixture.
        same = edit('preview.asset', asset='guide' if workflow=='exploration' else thumbnails[0]['asset'])
        assert any(entry['handle']==same['handle'] for entry in thumbnails), 'The visible Grid must have requested the tested model'
        thumb = next(entry for entry in thumbnails if entry['handle']==same['handle'])
        assert same['handle'] == thumb['handle']
        edit('preview.release', passed=False, handle=thumb['handle'])
        frames(20)
        assert edit('preview.inspect', handle=thumb['handle'])['renderCount'] == 1
        edit('preview.capture', handle=thumb['handle'], label='asset-thumbnail')
        if workflow=='exploration':
            assert Path(same['path']).name=='guide.gltf', 'Framing mask requires the declared guide model'
            image=Image.open(folder/'captures/asset-thumbnail.png').convert('RGB')
            def linear_channels(rgb):
                return [255*(v/255/12.92 if v/255<=.04045 else ((v/255+.055)/1.055)**2.4) for v in rgb]
            foreground=[(x,y) for y in range(image.height) for x in range(image.width)
                        if (lambda rgb: rgb[2]>100 and rgb[0]<50 and rgb[1]>80)(linear_channels(image.getpixel((x,y))))]
            assert foreground and min(y for _,y in foreground)>4 and max(y for _,y in foreground)<image.height-4, 'Thumbnail crops its public model'
        asset_path=Path(same['path'])
        content=json.loads(asset_path.read_text(encoding='utf-8'))
        content.setdefault('extras',{})['previewFingerprintFixture']=1
        asset_path.write_text(json.dumps(content),encoding='utf-8');frames(25)
        updated_thumbnails={entry['asset']:entry for entry in status()['thumbnails']}
        changed=updated_thumbnails[thumb['asset']]
        assert changed['fingerprint']!=thumb['fingerprint'] and changed['handle']!=thumb['handle']
        if workflow=='exploration':
            unaffected=next(entry for entry in thumbnails if entry['asset']!=thumb['asset'])
            retained=updated_thumbnails[unaffected['asset']]
            assert (retained['fingerprint'],retained['handle'])==(unaffected['fingerprint'],unaffected['handle']), \
                'An unrelated thumbnail must retain its cached view after asset refresh'
        edit('preview.inspect',passed=False,handle=thumb['handle'])
        set_asset_grid(False)
        edit('preview.clear');frames()
        # Camera preview is rendered through a real panel and stops when hidden.
        click('menu.View');frames();click('menu.window.analysis');frames()
        click('panel.capture')
        click('preview.camera');frames(15)
        camera = status()['camera'];assert camera and camera['renderCount'] > 1
        camera_handle=edit('preview.camera',enabled=True)['handle']
        edit('preview.release',passed=False,handle=camera_handle)
        edit('preview.resize',handle=camera_handle,extent=[400,200]);frames(15)
        assert edit('preview.inspect',handle=camera_handle)['extent']==[400,200]
        click('menu.View');click('menu.window.analysis');click('panel.capture');frames()
        count = status()['camera']['renderCount'];frames(20)
        assert status()['camera']['renderCount'] == count, 'Hidden panel continues rendering'
        edit('preview.clear');frames()
        assert json.loads(call('query', name='document.version'))['contentHash'] == json.loads(original)['contentHash']
        old=edit('preview.create',renderer='sample')['handle'];frames()
        edit('node.create',id='preview-invalidation-fixture');frames()
        edit('preview.inspect',passed=False,handle=old);edit('history.undo');frames()
        assert json.loads(call('query', name='document.version'))['contentHash'] == json.loads(original)['contentHash']
        # Automatic source detection, compiler failure preservation and recovery.
        baseline = status()['shaderGeneration']
        source_file = source / 'mesh.frag'
        valid = source_file.read_text(encoding='utf-8')
        source_file.write_text(valid + '\ninvalid shader syntax\n', encoding='utf-8')
        call('wait-until', name='developer.shaderState', equals='Error', timeoutMs=60000)
        assert status()['shaderGeneration'] == baseline
        source_file.write_text(valid + '\n// accepted source dependency\n', encoding='utf-8')
        call('wait-until', name='developer.shaderState', equals='Idle', timeoutMs=60000)
        accepted = status()['shaderGeneration'];assert accepted > baseline
        edit('preview.inspect', passed=False, handle=handles[0])
        if proof is not None:
            candidate = Path(options['scratchRoot']) / str(accepted) / 'binary'
            proof['candidate'] = {program['output']: digest(candidate / program['output'])
                                  for program in options['programs']}
        edit('developer.shader-rebuild');edit('developer.shader-cancel')
        call('wait-until', name='developer.shaderState', equals='Cancelled', timeoutMs=60000)
        assert status()['shaderGeneration'] == accepted
        old=edit('preview.create',renderer='sample')['handle'];frames()
        edit('preview.play');frames(20);edit('preview.inspect',passed=False,handle=old)
        edit('preview.stop');frames()
        window=find_window(process.pid);assert window
        user=ctypes.windll.user32
        user.MoveWindow.argtypes=[wintypes.HWND,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,wintypes.BOOL]
        user.ShowWindow.argtypes=[wintypes.HWND,ctypes.c_int]
        old=edit('preview.create',renderer='sample')['handle'];frames()
        user.MoveWindow(window,30,30,1440,900,True);frames(15)
        edit('preview.inspect',passed=False,handle=old)
        user.ShowWindow(window,6);time.sleep(.25);user.ShowWindow(window,9);frames(15)
        call('screenshot', label='r7-editor-' + workflow)
        call('wait-until', name='engine.screenshots', equals=1, timeoutMs=10000)
        # Closing the host while a compiler is owned must join and release it.
        edit('developer.shader-rebuild')
        ctypes.windll.user32.PostMessageW.argtypes=[wintypes.HWND,wintypes.UINT,wintypes.WPARAM,wintypes.LPARAM]
        ctypes.windll.user32.PostMessageW(window, 0x0010, 0, 0)
        process.wait(timeout=120)
    finally:
        if process.poll() is None:
            process.terminate();process.wait(timeout=5)
        stdout.close();stderr.close()
        (folder / 'control-results.json').write_text(json.dumps(evidence, indent=2) + '\n', encoding='utf-8')
    logs = (folder / 'stdout.log').read_text(encoding='utf-8') + (folder / 'stderr.log').read_text(encoding='utf-8')
    if proof is not None:
        proof.update(command=command, exitCode=process.returncode)
    assert process.returncode == 0, logs[-5000:]
    assert not any(marker in logs.lower() for marker in ('vuid-', 'validation error', 'sync-hazard', 'hazard detected')), logs[-10000:]
    assert 'Allocator after unload: buffers=0 images=0' in logs
    report = json.loads(runtime.read_text(encoding='utf-8'))
    assert not report['editorWorkspace']['uiErrors']
    return dict(workflow=workflow, status='passed', operations=len(evidence), shaderGeneration=accepted,
                physicalKeyboardMouse='not performed', synchronizationValidation=True)


def workflows(executable, config, output):
    stage = os.environ.get('AZURE_DEVTOOLS_HOST_STAGE', '')
    location = os.environ.get('AZURE_DEVTOOLS_HOST_PROOF')
    expected = os.environ.get('AZURE_DEVTOOLS_HOST_SHA256')
    if not stage:
        assert location is None and expected is None
        return [run(executable, output, name, config) for name in ('exploration', 'inspector')]
    if stage == 'exploration':
        assert location is None and expected is None
        folder = output / 'exploration'
        receipt = output / 'exploration.json'
        assert not folder.exists() and not receipt.exists()
        proof = dict(inputs=inputs(executable, config))
        proof['result'] = run(executable, output, 'exploration', config, proof)
        proof['artifacts'] = tree(folder)
        validate_exploration(proof, executable, config, folder)
        with receipt.open('x', encoding='utf-8') as stream:
            json.dump(proof, stream, indent=2)
        return None
    if stage != 'verify' or not location or not expected:
        raise ValueError('Incomplete devtools host stage or proof')
    path = Path(location).resolve(strict=True)
    raw = path.read_bytes()
    assert hashlib.sha256(raw).hexdigest() == expected
    proof = json.loads(raw)
    folder = path.parent / 'exploration'
    first = validate_exploration(proof, executable, config, folder)
    second = run(executable, output, 'inspector', config)
    assert digest(path) == expected
    validate_exploration(proof, executable, config, folder)
    return [first, second]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable', required=True, type=Path)
    parser.add_argument('--shader-config', required=True, type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='azure devtools host ') as temporary:
        output = args.output.resolve() if args.output else Path(temporary)
        if os.environ.get('AZURE_DEVTOOLS_HOST_STAGE') == 'exploration' and not args.output:
            parser.error('The exploration stage requires --output')
        results = workflows(args.executable.resolve(), args.shader_config.resolve(), output)
        if results is None:
            print('Exploration proof:', output / 'exploration.json')
            sys.exit(0)
        (output / 'summary.json').write_text(json.dumps(dict(status='passed', workflows=results), indent=2) + '\n', encoding='utf-8')
        print(json.dumps(results))
