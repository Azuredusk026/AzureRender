"""Check the two blank project templates, browser cleanup and project switching."""
import argparse
import json
from pathlib import Path
import shutil
import time
import uuid

import engine_paths
from editor_test_host import EditorHost
from test_studio_gui import require, title, verify_default

TEMPLATES = {'empty-3d': ('Empty 3D', 'Scene', 'perspective', 0),
             'empty-2d': ('Empty 2D', 'Canvas', 'orthographic', 2)}


def catalog(examples):
    entries = json.loads((examples / 'project-templates.json').read_bytes())['templates']
    assert [row['id'] for row in entries] == list(TEMPLATES), entries
    for row in entries:
        name, scene, _, count = TEMPLATES[row['id']]
        assert row['label'] == row['labelEn'] == name and row['description'] and row['descriptionEn']
        folder = examples / row['id']
        project = json.loads((folder / 'project.azureproject').read_bytes())
        assert project['name'] == name and not project.get('plugins') and not project['runtime']['systems']
        assert project['startupScene'] == 'assets:/' + scene + '.azurelevel'
        level = json.loads((folder / 'assets' / (scene + '.azurelevel')).read_bytes())
        assert not level['resources'] and len(level['nodes']) == count
        if count:
            components = {key: value['data'] for node in level['nodes'] for key, value in node['components'].items()}
            assert components['azure.game-ui']['asset'] == 'assets:/canvas.rml'
            assert components['azure.camera']['orthographic']
            assert (folder / 'assets/canvas.rml').is_file()
    return entries


def check_window(host, key):
    name, scene, projection, count = TEMPLATES[key]
    state = require(host, 'play', 'assets.search')
    assert state['project']['name'] == name and title(host) == f'{name} - {scene} — Azure Studio'
    assert state['nodeCount'] == count and not state['dirty'] and not state['toolGroups']
    assert state['viewportView']['projection'] == projection, state['viewportView']
    if not count:
        assert not state['selection']
    else:
        require(host, 'node.camera', 'node.canvas')
    host.screenshot(key)
    original = host.query('document.contentHash')
    host.click('play')
    assert require(host, 'stop')['previewMode'] == 'play'
    host.click('stop')
    assert require(host, 'play')['previewMode'] == 'edit' and host.query('document.contentHash') == original
    return dict(title=title(host), nodes=count, projection=projection, preview=True)


def run(executable, output, examples):
    rows = catalog(examples)
    root = output / ('run-' + uuid.uuid4().hex[:8])
    for key in TEMPLATES:
        shutil.copytree(examples / key, root / key, ignore=shutil.ignore_patterns('.azure'))
    scene = root / 'empty-3d/project.azureproject'
    canvas = root / 'empty-2d/project.azureproject'
    history = root / 'browser/config/recent-projects.json'
    history.parent.mkdir(parents=True)
    history.write_text(json.dumps(dict(schemaVersion=1, projects=[
        dict(id='removed', name='已移动', path=str(root / 'missing.azureproject')),
        dict(id='invalid', name='未完成', path=str(root / 'invalid.azureproject'))])), encoding='utf-8')
    (root / 'invalid.azureproject').write_text('{', encoding='utf-8')
    result = dict(root=str(root), templates=list(TEMPLATES))
    with EditorHost(executable, scene, root / 'browser') as host:
        result['layout'] = verify_default(host)
        assert host.edit('project.templates') == [{k: row[k] for k in ('id', 'label', 'description')} for row in rows]
        result['3d'] = check_window(host, 'empty-3d')
        host.click('menu.File')
        host.click('menu.Projects')
        state = require(host, 'project.clear-unavailable', 'project.recent.' + host.workspace()['project']['id'])
        assert {k for k in state['widgets'] if k.startswith('project.template.')} == {'project.template.' + k for k in TEMPLATES}
        host.screenshot('recent-projects')
        host.click('project.clear-unavailable')
        require(host, 'toast.recent-cleaned')
        records = json.loads(history.read_bytes())['projects']
        assert len(records) == 1 and Path(records[0]['path']) == scene, records
        assert (root / 'invalid.azureproject').read_bytes() == b'{'
        host.click('tab.viewport')
        for key, project in [('empty-2d', canvas), ('empty-3d', scene)]:
            host.edit('project.open', path=str(project))
            deadline = time.monotonic() + 30
            while Path(host.workspace()['project']['path']) != project:
                assert time.monotonic() < deadline, host.workspace()['feedback']
                host.frames()
            host.frames(12)
            assert host.workspace()['viewportView']['projection'] == TEMPLATES[key][2]
        host.click('menu.GameObject')
        host.click('preset.empty')
        assert host.workspace()['dirty'] and host.workspace()['nodeCount'] == 1
        host.click('save')
        assert not host.workspace()['dirty']
        assert len(json.loads((scene.parent / 'assets/Scene.azurelevel').read_bytes())['nodes']) == 1
        result.update(clearInvalid=True, switchBothWays=True, editBlank=True)
    with EditorHost(executable, canvas, root / 'canvas') as host:
        verify_default(host)
        result['2d'] = check_window(host, 'empty-2d')
    payload = json.dumps(result, ensure_ascii=False, indent=2)
    (root / 'summary.json').write_text(payload, encoding='utf-8')
    (output / 'latest.json').write_text(payload, encoding='utf-8')
    print(payload)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    executable = args.executable.resolve()
    installed = executable.parent.parent / 'share/AzureRender/examples'
    source = installed if executable.parent.name == 'bin' else engine_paths.ROOT / 'examples'
    run(executable, args.output.resolve(), source)
