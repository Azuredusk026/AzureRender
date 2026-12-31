"""Release checks for safe editing in Azure Studio."""
import argparse
import json
import uuid
from pathlib import Path

import engine_paths
from editor_test_host import EditorHost
from test_editor_experience import native_key, press, type_text
from test_studio_gui import project_copy, require
from studio_dialog import choose_path


def rename(host):
    host.click('node.asset-a')
    before = host.workspace()

    def start(value):
        native_key(host, 'F2')
        require(host, 'outliner.rename-input')
        type_text(host, value)

    start('蓝色样本')
    host.click('node.observer')  # The destination row precedes the edit in the tree.
    after = host.workspace()
    assert after['selection'] == ['observer'], after['selection']
    assert after['undoCount'] == before['undoCount'] + 1, 'Clicking away dropped the edit'
    host.click('node.asset-a')
    assert host.workspace()['selectedName'] == '蓝色样本'
    press(host, 'Z', ctrl=True)
    assert host.workspace()['selectedName'] == before['selectedName']
    press(host, 'Y', ctrl=True)
    assert host.workspace()['selectedName'] == '蓝色样本'
    start('第二次命名')
    host.click('node.asset-b')
    assert host.workspace()['selection'] == ['asset-b']
    host.click('node.asset-a')
    assert host.workspace()['selectedName'] == '第二次命名'
    start('跨面板命名')
    host.click('assets.search')
    assert host.workspace()['selectedName'] == '跨面板命名'
    host.click('node.asset-a')
    start('取消')
    press(host, 'Escape')
    assert host.workspace()['selectedName'] == '跨面板命名'
    start('   ')
    press(host, 'Enter')
    invalid = require(host, 'toast.rename-empty')
    assert 'outliner.rename-input' not in invalid['widgets']
    assert invalid['selectedName'] == '跨面板命名' and invalid['undoCount'] == before['undoCount'] + 3
    start('　 ')
    host.click('node.asset-b')
    host.click('node.asset-a')
    assert host.workspace()['selectedName'] == '跨面板命名', 'Full-width space is an empty name'
    assert host.workspace()['undoCount'] == before['undoCount'] + 3
    start('最终样本')
    press(host, 'Enter')
    state = host.workspace()
    assert state['selectedName'] == '最终样本' and state['undoCount'] == before['undoCount'] + 4
    host.click('save')
    assert not host.workspace()['dirty']
    host.screenshot('rename-saved')
    return dict(blur=['above', 'below', 'assets'], escape=True, emptyRejected=True, enter=True, undoRedo=True)


def shortcuts(host):
    prefix = 'editor.shortcuts.'

    def state():
        host.frames(3)
        values = host.edit('settings.describe', search=prefix)
        return {k.removeprefix(prefix): row['value'] for k, row in values.items()}

    initial = state()
    assert initial['move'] == 'W' and initial['rotate'] == 'E'
    host.edit('settings.set', name=prefix + 'move', value='T', source='user-file')
    host.frames()
    host.edit('settings.set', name=prefix + 'rotate', value='W', source='user-file')
    desired = dict(initial, move='T', rotate='W')
    assert state() == desired
    host.click('menu.Edit')
    host.click('menu.preferences')
    host.click('settings.search')
    type_text(host, prefix + 'move')
    host.click('setting.reset.' + prefix + 'move')
    current = state()
    assert current == desired, ('Reset produced a duplicate W binding', current)
    require(host, 'setting.conflict.' + prefix + 'move')
    host.screenshot('reset-protected')
    host.edit('settings.reset', passed=False, name=prefix + 'move', source='user-file')
    assert state() == desired
    host.edit('settings.reset', name=prefix + 'rotate', source='user-file')
    host.frames()
    host.click('setting.reset.' + prefix + 'move')
    assert state() == initial
    host.edit('settings.set', name=prefix + 'move', value='T')
    host.frames()
    host.edit('settings.set', name=prefix + 'rotate', value='W')
    assert state() == desired
    host.edit('settings.reset', passed=False, name=prefix + 'move')
    assert state() == desired
    host.edit('settings.reset', name=prefix + 'rotate')
    host.frames()
    host.edit('settings.reset', name=prefix + 'move')
    assert state() == initial
    return dict(protected=desired, restored=initial, sources=['console', 'user-file'])


def build_paths(host):
    host.click('build')
    before = require(host, 'output.path', 'output.browse', 'install.path', 'install.browse')['build']
    assert not before['output'] and not before['replace']
    host.click('project.build.replace')
    assert host.workspace()['build']['replace']
    host.click('output.path')
    type_text(host, 'C:/cannot-type-this-here')
    assert host.workspace()['build']['output'] == '', 'Output accepted manual path entry'
    destination = host.output / '目录选择 测试'
    destination.mkdir()
    choose_path(host, 'output.browse', destination, directory=True)
    assert Path(host.workspace()['build']['output']) == destination
    assert not host.workspace()['build']['replace'], 'Overwrite consent belongs to the old destination'
    choose_path(host, 'output.browse', None, directory=True)
    assert Path(host.workspace()['build']['output']) == destination
    host.click('install.path')
    press(host, 'A', ctrl=True)
    type_text(host, '../bad-install')
    assert host.workspace()['build']['install'] == before['install']
    choose_path(host, 'install.browse', destination, directory=True)
    assert Path(host.workspace()['build']['install']) == destination
    host.screenshot('build-read-only')
    return dict(directory=True, manualEntry=False, cancelPreserved=True, overwriteReset=True)


def asset_paths(host):
    from test_editor_experience import replace_text
    game = Path(host.workspace()['project']['path']).parent
    directory = game / 'assets' / '新建内容'
    directory.mkdir()
    host.click('tool.scripts')
    require(host, 'script.template-path', 'script.browse', 'script.name')
    host.click('script.template-path')
    type_text(host, '../../../outside')
    for name in ('../bad.lua', 'CON.lua', 'foo.py', 'Bad:Name.lua'):
        replace_text(host, 'script.name', name)
        require(host, 'script.invalid')
        host.click('script.create')
        assert not (game / 'bad.lua').exists()
    replace_text(host, 'script.name', 'Door.lua')
    choose_path(host, 'script.browse', host.output, directory=True)
    require(host, 'toast.folder-error')
    assert not (host.output / 'Door.lua').exists()
    choose_path(host, 'script.browse', directory, directory=True)
    host.click('script.create')
    require(host, 'script.locate-created')
    assert (directory / 'Door.lua').is_file()
    host.screenshot('script-created')
    host.click('node.asset-a')
    host.click('tool.prefabs')
    require(host, 'prefab.output', 'prefab.browse', 'prefab.name')
    replace_text(host, 'prefab.name', 'bad/Name.azureprefab')
    require(host, 'prefab.invalid')
    choose_path(host, 'prefab.browse', directory, directory=True)
    replace_text(host, 'prefab.name', 'Box.azureprefab')
    host.click('prefab.create')
    assert (directory / 'Box.azureprefab').is_file()
    host.screenshot('prefab-created')
    return dict(rejectExternal=True, invalidNames=True, created=['Door.lua', 'Box.azureprefab'])


def details(host):
    from test_editor_experience import replace_text
    project = Path(host.workspace()['project']['path']).parent
    host.click('node.asset-a')
    state = require(host, 'inspector.advanced')
    assert 'inspector.copy-id' not in state['widgets']
    host.click('inspector.advanced')
    require(host, 'inspector.copy-id', 'inspector.copy-scene-id', 'inspector.copy-version')
    host.screenshot('advanced-info')
    host.click('inspector.copy-id')
    require(host, 'toast.copied')
    host.click('inspector.advanced')
    assert 'inspector.copy-id' not in host.workspace()['widgets']
    host.click('assets.expand')
    replace_text(host, 'assets.search', 'cube.gltf')
    model = next(item['id'] for item in host.workspace()['visibleAssets'] if item['type'] == 'model')
    host.click('asset.' + model, button='right')
    assert 'asset.copy-id' not in host.workspace()['widgets']
    host.click('asset.advanced')
    require(host, 'asset.copy-id')
    host.click('asset.copy-id')
    require(host, 'toast.copied')
    host.click('asset.' + model, button='right')
    host.click('asset.duplicate')
    require(host, 'content.path', 'content.browse', 'content.value')
    replace_text(host, 'content.value', '../outside.gltf')
    require(host, 'content.invalid')
    host.click('content.plan')
    assert 'content.apply' not in host.workspace()['widgets']
    replace_text(host, 'content.value', 'Copy.gltf')
    folder = project / 'assets' / 'Copies'
    folder.mkdir(exist_ok=True)
    choose_path(host, 'content.browse', folder, directory=True)
    host.click('content.plan')
    host.click('content.apply')
    assert (folder / 'Copy.gltf').is_file() and not (project / 'outside.gltf').exists()
    assert (project / 'assets/cube.gltf').is_file()
    assert not host.workspace()['dirty']
    return dict(advancedInfo=True, nodeCopy=True, assetCopy=True, duplicate='Copies/Copy.gltf')


def material_graph(host):
    path = Path(host.workspace()['project']['path']).parent / 'assets/Material.azurematerial'
    host.click('assets.import-create')
    host.click('assets.create-material')
    host.click('material.create.azure.pbr')
    before = path.read_bytes()
    require(host, 'material.graph.toggle', 'material.preview')
    host.click('material.graph.toggle')
    state = require(host, 'material.graph.node.0', 'material.graph.node.1', 'material.graph.advanced')
    assert 'material.graph.copy-id' not in state['widgets']
    host.click('material.graph.node.1')
    require(host, 'material.graph.selected.1')
    host.screenshot('material-graph')
    host.click('material.graph.advanced')
    host.click('material.graph.copy-id')
    require(host, 'toast.copied')
    host.click('material.graph.advanced')
    assert 'material.graph.copy-id' not in host.workspace()['widgets']
    assert before == path.read_bytes(), 'Selection and copying must leave the graph unchanged'
    host.click('material.graph.toggle')
    host.click('material.close')
    return dict(select=True, advancedCopy=True, unchanged=True)


CASES = {'material-graph': material_graph, 'rename': rename, 'shortcuts': shortcuts, 'build-paths': build_paths, 'asset-paths': asset_paths,
         'details': details}


def run(executable, output, only):
    root = output / ('run-' + uuid.uuid4().hex[:8])
    project = project_copy('assets_public/scene_inspector', root / 'game')
    summary = dict(root=str(root), executable=str(executable))
    for name, check in CASES.items():
        if only and name != only:
            continue
        with EditorHost(executable, project, root / name, startup_timeout=90) as host:
            summary[name] = check(host)
            assert not host.workspace()['uiErrors']
    report = json.dumps(summary, indent=2, ensure_ascii=False)
    (root / 'summary.json').write_text(report, encoding='utf-8')
    (output / 'latest.json').write_text(report, encoding='utf-8')
    print(report)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--only', choices=CASES)
    args = parser.parse_args()
    run(args.executable.resolve(), args.output.resolve(), args.only)
