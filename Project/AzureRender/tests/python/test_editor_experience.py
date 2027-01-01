"""Replay the installed editor via its authenticated ImGui input and observation APIs."""
import argparse
import json
from pathlib import Path
import shutil
import uuid

import engine_paths
from editor_test_host import EditorHost
from editor_test_host import EditorWindow
from PIL import Image


def type_text(host, text):
    host.call('input', event=dict(action='text', text=text))
    host.frames()


def choose_language(host, value):
    host.click('settings.search')
    type_text(host, 'editor.language')
    host.click('setting.editor.language')
    host.click(f'settings.language.{value}')
    state = host.workspace()
    assert state['settings']['editor.language']['value'] == value
    assert state['panels']['settings']['title'] == ('Preferences###settings', '偏好設定###settings')[value]
    saved = json.loads((host.output / 'config/settings.json').read_text(encoding='utf-8'))
    assert saved['values']['editor.language'] == value


def check_menus(executable, project, root, open_tutorial):
    installed = executable.parent.parent / 'share/AzureRender'
    if open_tutorial:
        build = json.loads((installed / 'runtime-build.json').read_text(encoding='utf-8'))
        assert build['configuration'] == 'Release', build['configuration']
        tutorial = installed / 'docs/tutorials/editor-interface.md'
        assert tutorial.is_file(), tutorial
    with EditorHost(executable, project, root / 'standard', startup_timeout=120) as host:
        original = host.query('document.contentHash')
        assert host.workspace()['settings']['editor.language']['value'] == 0
        host.click('menu.View')
        assert {'menu.packages', 'menu.window.general', 'menu.window.render', 'menu.window.animation',
                'menu.window.audio', 'menu.window.ui', 'menu.window.narrative', 'menu.window.effects',
                'menu.window.analysis', 'menu.window.layout'} <= host.workspace()['widgets'].keys()
        host.click('menu.window.general')
        state = host.workspace()
        menu = state['widgets']
        assert 'panel.viewport' in menu and 'panel.assistance' in menu
        assert 'ui-catalog' not in state['panels'] and 'panel.ui-catalog' not in menu
        assert 'panel.npr-study' not in menu
        host.screenshot('experience-window-en')
        host.click('panel.assistance')
        assert 'assistance.unavailable' in host.workspace()['widgets']
        host.click('assistance.configure')
        assert 'setting.ai.enabled' in host.workspace()['widgets']
        host.click('menu.Help')
        assert {'menu.about', 'menu.interface', 'menu.shortcuts'} <= host.workspace()['widgets'].keys()
        host.click('menu.shortcuts')
        assert 'shortcuts.close' in host.workspace()['widgets']
        host.screenshot('experience-shortcuts')
        host.click('shortcuts.preferences')
        assert 'shortcuts.close' not in host.workspace()['widgets']
        host.click('settings.developerTools')
        width_en = host.workspace()['widgets']['menu.View'][2]
        choose_language(host, 1)
        width_zh = host.workspace()['widgets']['menu.View'][2]
        assert width_en != width_zh, 'Language change must reach the menu bar'
        assert not host.workspace()['uiErrors'] and host.query('document.contentHash') == original

    # Reopen the exact persisted preferences in an isolated process with its own logs.
    shutil.copytree(root / 'standard/config', root / 'developer/config',
                    ignore=shutil.ignore_patterns('logs'))
    with EditorHost(executable, project, root / 'developer', startup_timeout=120) as host:
        assert host.workspace()['settings']['editor.language']['value'] == 1
        host.click('menu.Help')
        host.click('menu.interface')
        assert {'guide.local', 'guide.close'} <= host.workspace()['widgets'].keys()
        host.screenshot('experience-guide-zh-tw')
        press(host, 'Escape')
        assert 'guide.close' not in host.workspace()['widgets']
        host.click('menu.View')
        host.click('menu.window.analysis')
        assert 'panel.ui-catalog' in host.workspace()['widgets']
        host.screenshot('experience-window-zh-tw')
        host.click('panel.ui-catalog')
        assert host.workspace()['panels']['ui-catalog']['open']
        samples = [key for key in host.workspace()['widgets'] if key.startswith('catalog.') and key.endswith('.0.normal')]
        assert len(samples) == 4, samples
        for sample in samples:
            host.click(sample)
            keys = host.workspace()['widgets']
            assert sample.replace('.normal', '.selected') in keys
            assert sample.replace('.0.normal', '.1.normal') in keys
        host.click('menu.Edit')
        host.click('menu.preferences')
        choose_language(host, 0)
        assert host.workspace()['widgets']['menu.View'][2] == width_en
        if open_tutorial:
            host.click('menu.Help')
            host.click('menu.interface')
            host.click('guide.local')
            host.click('tab.console')
            logs = host.workspace()['consoleView']['visible']
            assert any('Opened local tutorial' in row['text'] and tutorial.as_posix() in row['text'].replace('\\', '/')
                       for row in logs), logs
        assert not host.workspace()['uiErrors'] and host.query('document.contentHash') == original
    return dict(developerOptIn=True, studyHidden=True, assistanceSettings=True,
                shortcutDialog=True, tutorialSystemOpen=open_tutorial, language=[0, 1, 0])


def press(host, key, ctrl=False):
    for down in (True, False):
        host.call('input', event=dict(action='key', key=key, down=down, ctrl=ctrl and down))
        host.frames(2)


def native_key(host, key, ctrl=False):
    """Deliver Windows key messages only to this test process, through GLFW."""
    window = EditorWindow(host.process.pid)
    assert window.find()
    identity = 0x71 if key == 'F2' else ord(key)

    def send(code, down):
        scan = window.user.MapVirtualKeyW(code, 0)
        flags = 1 | (scan << 16) | (0 if down else (3 << 30))
        assert window.user.PostMessageW(window.handle, 0x100 if down else 0x101, code, flags)
        host.evidence.append(dict(op='native-key', fields=dict(code=code, down=down)))
        host.frames(2)

    if ctrl:
        send(0x11, True)
    try:
        send(identity, True)
        send(identity, False)
    finally:
        if ctrl:
            send(0x11, False)
    host.frames(3)


def replace_text(host, field, text):
    host.click(field)
    press(host, 'A', ctrl=True)
    type_text(host, text)
    press(host, 'Enter')


def hover_disabled(host, target, hint):
    assert hint not in host.workspace()['widgets']
    host.call('input', event=dict(action='mouse', target=target, down=False))
    host.frames(30)
    assert hint in host.workspace()['widgets'], (target, hint)


def check_capture(host, open_directory):
    host.click('menu.View')
    host.click('menu.window.analysis')
    host.click('panel.capture')
    label = 'experience-' + uuid.uuid4().hex[:12]
    captured = host.executable.parent / 'captures' / f'{label}.png'
    assert not captured.exists()
    replace_text(host, 'capture.label', label)
    host.click('capture.viewport')
    for _ in range(16):
        if captured.is_file() and 'toast.captured' in host.workspace()['widgets']:
            break
        host.frames()
    assert {'toast.captured', 'toast.captured.action'} <= host.workspace()['widgets'].keys()
    with Image.open(captured) as png:
        assert png.format == 'PNG' and png.width >= 480 and png.height >= 270
        png.verify()
    host.screenshot('experience-capture-toast')
    if open_directory:
        host.click('toast.captured.action')
        visible = host.workspace()['widgets']
        assert 'toast.captured' not in visible and 'toast.open-error' not in visible
    shutil.copyfile(captured, host.output / 'viewport.png')


def check_project_restore(host):
    host.click('menu.Edit')
    host.click('menu.project-settings')
    host.click('settings.search')
    key = 'render.qualityTier'
    type_text(host, key)
    initial = host.workspace()
    assert initial['panels']['settings']['title'] == 'Project Settings###settings'
    assert 'settings.dirty' not in initial['widgets'] and 'setting.restart.' + key in initial['widgets']
    host.click('setting.' + key)
    host.click('setting.' + key + '.1')
    pending = host.workspace()
    assert pending['panels']['settings']['title'] == 'Project Settings *###settings'
    assert 'settings.dirty' in pending['widgets']
    assert pending['settings'][key]['restartProjectValue'] == 1
    assert pending['settings'][key]['value'] == initial['settings'][key]['value']
    host.screenshot('experience-project-dirty')
    host.click('settings.restore')
    restored = host.workspace()
    assert restored['panels']['settings']['title'] == 'Project Settings###settings'
    assert 'settings.dirty' not in restored['widgets']
    assert restored['settings'][key] == initial['settings'][key]


def check_transfers(host, root):
    from test_editor_import_result import wait_for_task
    host.click('tab.assets')
    cube = next(row['id'] for row in host.workspace()['visibleAssets'] if row['type'] == 'model')
    host.click('asset.' + cube, button='right')
    assert 'asset.copy-id' not in host.workspace()['widgets']
    host.click('asset.advanced')
    host.click('asset.copy-id')
    widgets = host.workspace()['widgets']
    assert 'toast.copied' in widgets
    if 'toast.captured.action' in widgets:
        _, y, _, h = widgets['toast.captured.action']
        assert y + h < widgets['assets.import-create'][1], 'Capture notification blocks content operations'
    host.click('assets.import-create')
    host.click('assets.export')
    from studio_dialog import choose_field
    choose_field(host, 'export.path', root / 'exported')
    host.click('export.plan')
    host.click('export.start')
    task = next(t for t in host.workspace()['tasks'] if t['source'] == 'asset.export')
    result = wait_for_task(host, task['id'])
    assert result['state'] == 'completed' and Path(result['result']['output']).is_file(), result
    assert 'toast.export' in host.workspace()['widgets']
    host.click('export.close')

    source = root / 'imported.gltf'
    shutil.copy2(root / 'game/assets/cube.gltf', source)
    task = host.edit('asset.import-drop', path=str(source), place=False)
    assert wait_for_task(host, task)['state'] == 'completed'
    assert 'toast.import' in host.workspace()['widgets']
    broken = root / 'missing.gltf'
    document = json.loads(source.read_bytes())
    document['buffers'][0]['uri'] = 'missing.bin'
    broken.write_text(json.dumps(document), encoding='utf-8')
    task = host.edit('asset.import-drop', path=str(broken), place=False)
    assert wait_for_task(host, task)['state'] == 'failed'
    assert 'toast.import-error' in host.workspace()['widgets']


def check_feedback(executable, project, root, open_directory):
    with EditorHost(executable, project, root / 'feedback', startup_timeout=120) as host:
        host.click('node.asset-a')
        host.click('node.asset-b', ctrl=True)
        assert set(host.workspace()['selection']) == {'asset-a', 'asset-b'}
        hover_disabled(host, 'name', 'hint.inspector.name')
        host.click('node.observer')
        host.click('tool.scripts')
        host.click('script.backend')
        host.click('script.backend.coreclr')
        # Allow a smaller dock to bring the attach row into view.
        host.call('input', event=dict(action='mouse', target='panelrect.scripts', down=False))
        host.frames()
        host.call('input', event=dict(action='wheel', y=-3))
        host.frames()
        hover_disabled(host, 'script.create-attach', 'hint.script.attach')
        host.screenshot('experience-disabled-attach')
        host.click('script.create-attach')
        assert not (project.parent / 'assets/NewBehaviour.cs').exists()
        assert not host.workspace()['dirty']

        replace_text(host, 'name', '观察对象')
        assert host.workspace()['dirty']
        host.click('node.observer', button='right')
        hover_disabled(host, 'outliner.export', 'hint.outliner.export')
        press(host, 'Escape')
        native_key(host, 'S', ctrl=True)
        saved = host.workspace()
        assert 'toast.saved' in saved['widgets'] and not saved['dirty']
        level = json.loads((project.parent / 'assets/inspection.azurelevel').read_bytes())
        assert next(node['name'] for node in level['nodes'] if node['id'] == 'observer') == '观察对象'
        assert 'inspector.copy-id' not in host.workspace()['widgets']
        host.click('inspector.advanced')
        host.click('inspector.copy-id')
        assert 'toast.copied' in host.workspace()['widgets']
        check_project_restore(host)
        check_capture(host, open_directory)
        check_transfers(host, root)
        assert not host.workspace()['uiErrors']
    return dict(toasts=['saved', 'copied', 'captured', 'export', 'import', 'import-error'], capturePng=True, directoryButton=True, directorySystemOpen=open_directory,
                disabledHints=['inspector.name', 'script.attach', 'outliner.export'], projectRestore=True)


def palette(host, query, target, screenshot=None, *, cancel=False):
    native_key(host, 'K', ctrl=True)
    assert 'palette.search' in host.workspace()['widgets']
    type_text(host, query)
    matches = [key for key in host.workspace()['widgets'] if key.startswith('palette.')]
    assert 'palette.' + target in matches, (query, matches)
    if screenshot:
        host.screenshot(screenshot)
    press(host, 'Escape' if cancel else 'Enter')
    state = host.workspace()
    assert 'palette.search' not in state['widgets']
    return state


def check_inline_rename(host):
    host.click('node.asset-a')
    before = host.workspace()
    native_key(host, 'F2')
    editing = host.workspace()
    x, y, w, h = editing['widgets']['outliner.rename-input']
    left, top, width, height = editing['panels']['outliner']['rect']
    assert left <= x < x + w <= left + width and top <= y < y + h <= top + height
    type_text(host, '取消编辑')
    native_key(host, 'K', ctrl=True)
    assert 'palette.search' not in host.workspace()['widgets'], 'Name editing owns the keyboard'
    press(host, 'Escape')
    cancelled = host.workspace()
    assert cancelled['undoCount'] == before['undoCount'] and cancelled['selectedName'] == before['selectedName']

    native_key(host, 'F2')
    type_text(host, '蓝色样本')
    host.screenshot('experience-inline-rename')
    press(host, 'Enter')
    renamed = host.workspace()
    assert renamed['selectedName'] == '蓝色样本' and renamed['undoCount'] == before['undoCount'] + 1
    press(host, 'Z', ctrl=True)
    assert host.workspace()['selectedName'] == before['selectedName']
    press(host, 'Y', ctrl=True)
    assert host.workspace()['selectedName'] == '蓝色样本'


def check_subtree(host, project):
    host.click('node.asset-a')
    native_key(host, 'C', ctrl=True)
    assert 'toast.node-copy' in host.workspace()['widgets']
    host.click('node.asset-a', button='right')
    host.click('outliner.rename')
    assert 'outliner.rename-input' in host.workspace()['widgets']
    type_text(host, '蓝色原件')
    press(host, 'Enter')
    assert host.workspace()['selectedName'] == '蓝色原件'
    host.click('node.observer')
    host.click('tab.viewport')  # Copy in the tree and paste from a different dock.
    before = host.workspace()
    assert before['selection'] == ['observer']
    native_key(host, 'V', ctrl=True)
    pasted = host.workspace()
    assert pasted['nodeCount'] == before['nodeCount'] + 2 and pasted['undoCount'] == before['undoCount'] + 1
    duplicate, = pasted['selection']
    assert pasted['selectedName'] == '蓝色样本', 'Paste must use the snapshot taken at copy time'
    press(host, 'Z', ctrl=True)
    assert host.workspace()['document']['contentHash'] == before['document']['contentHash']
    press(host, 'Y', ctrl=True)
    assert host.workspace()['document']['contentHash'] == pasted['document']['contentHash']
    assert palette(host, 'svscn', 'command.document.save', cancel=True)['dirty']
    assert palette(host, '保场', 'command.document.save', cancel=True)['dirty']
    saved = palette(host, '儲場', 'command.document.save', 'experience-palette-save')
    assert not saved['dirty'] and 'toast.saved' in saved['widgets']
    level = json.loads((project.parent / 'assets/inspection.azurelevel').read_bytes())
    nodes = {node['id']: node for node in level['nodes']}
    assert nodes['asset-a']['name'] == '蓝色原件' and nodes['asset-b']['parentId'] == 'asset-a'
    assert nodes[duplicate]['parentId'] == 'observer' and nodes[duplicate]['name'] == '蓝色样本'
    child, = [node for node in nodes.values() if node['parentId'] == duplicate]
    assert child['id'] != 'asset-b' and child['resourceId'] == nodes['asset-b']['resourceId']
    # Compare the v1 fixture with its migrated v2 script, including the default library set.
    script = child['components']['azure.script']
    source = nodes['asset-b']['components']['azure.script']['data']
    assert script['version'] == 2 and script['data'] == {'enabled': True, 'librarySet': '', **source}


def create_assets(host):
    host.click('tab.assets')
    if 'assets.expand' in host.workspace()['widgets']:
        host.click('assets.expand')
    created = {}
    for kind in ('material', 'level', 'prefab'):
        rows = host.workspace()['visibleAssets']
        host.click('asset.' + rows[len(rows) // 2]['id'], button='right')
        if kind == 'material':
            host.screenshot('experience-asset-menu')
        host.click('asset.new.' + kind)
        path = f'assets:/New{kind.title()}.azure{kind}'
        row = next(item for item in host.edit('assets.catalog', type=kind) if item['path'] == path)
        assert row['ready'] and host.workspace()['contentNavigation']['selected'] == [row['id']]
        created[kind] = row['id']
    return created


def check_workflows(executable, project, root):
    with EditorHost(executable, project, root / 'workflows', startup_timeout=120) as host:
        # Arrange a two-node subtree using the same registered operation as scene editing.
        host.edit('node.reparent', id='asset-b', parent='asset-a')
        host.frames()
        check_inline_rename(host)
        check_subtree(host, project)
        host.click('menu.commands')
        type_text(host, '快捷键总览')
        host.click('palette.command.menu.shortcuts')
        assert 'shortcuts.close' in host.workspace()['widgets']
        host.click('shortcuts.close')
        assert palette(host, '蓝原', 'node.asset-a')['selection'] == ['asset-a']
        assert 'settings.search' in palette(host, 'sttngs', 'panel.settings')['widgets']
        created = create_assets(host)
        state = palette(host, 'nwmtrl', 'asset.' + created['material'], 'experience-palette-asset')
        assert state['contentNavigation']['selected'] == [created['material']]
        assert 'asset.' + created['material'] in state['widgets']
        assert host.edit('material.describe', asset=created['material'])['document']
        host.edit('document.open', path=created['level'])
        host.frames()
        assert host.workspace()['nodeCount'] == 0
        host.edit('prefab.place', asset=created['prefab'], instance='fresh')
        host.frames()
        state = host.workspace()
        assert state['nodeCount'] == 1 and state['selection'] == ['fresh:root'] and not state['uiErrors']
    return dict(inlineRename=['F2', 'context'], cancel=True, undoRedo=True, copiedSubtreeSize=2,
                pasteFocus='viewport', palette=['command', 'node', 'panel', 'asset'], createdAssets=created)


def run(executable, output, open_tutorial, only):
    root = output / ('run-' + uuid.uuid4().hex[:8])
    shutil.copytree(engine_paths.ROOT / 'assets_public/scene_inspector', root / 'game',
                    ignore=shutil.ignore_patterns('.azure'))
    project = root / 'game/project.azureproject'
    summary = dict(passed=True, executable=str(executable), root=str(root),
                   input='Dear ImGui replay and targeted Windows key messages', physicalInput=False)
    if only in (None, 'menus'):
        summary['menus'] = check_menus(executable, project, root, open_tutorial)
    if only in (None, 'feedback'):
        summary['feedback'] = check_feedback(executable, project, root, open_tutorial)
    if only in (None, 'workflows'):
        summary['workflows'] = check_workflows(executable, project, root)
    report = json.dumps(summary, indent=2, ensure_ascii=False)
    (root / 'summary.json').write_text(report, encoding='utf-8')
    (output / 'latest.json').write_text(report, encoding='utf-8')
    print(report)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--open-tutorial', action='store_true',
                        help='Open the installed tutorial and capture directory with their system handlers')
    parser.add_argument('--only', choices=('menus', 'feedback', 'workflows'))
    args = parser.parse_args()
    run(args.executable.resolve(), args.output.resolve(), args.open_tutorial, args.only)
