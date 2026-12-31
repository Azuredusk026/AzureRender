"""Replay the installed editor via its authenticated ImGui input and observation APIs."""
import argparse
import json
from pathlib import Path
import shutil
import uuid

import engine_paths
from editor_test_host import EditorHost


def type_text(host, text):
    host.call('input', event=dict(action='text', text=text))
    host.frames()


def choose_language(host, value):
    host.click('settings.search')
    type_text(host, 'editor.language')
    host.click('setting.editor.language')
    host.click(f'settings.language.{value}')
    assert host.workspace()['settings']['editor.language']['value'] == value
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
        host.click('menu.View')
        state = host.workspace()
        menu = state['widgets']
        assert 'panel.viewport' in menu and 'panel.assistance' in menu
        assert 'ui-catalog' not in state['panels'] and 'panel.ui-catalog' not in menu
        assert 'panel.npr-study' not in menu
        host.screenshot('experience-window-zh')
        host.click('panel.assistance')
        assert 'assistance.unavailable' in host.workspace()['widgets']
        host.click('assistance.configure')
        assert 'setting.ai.enabled' in host.workspace()['widgets']
        host.click('menu.Help')
        assert {'menu.tutorial', 'menu.interface', 'menu.shortcuts'} <= host.workspace()['widgets'].keys()
        host.click('menu.shortcuts')
        assert 'shortcuts.close' in host.workspace()['widgets']
        host.screenshot('experience-shortcuts')
        host.click('shortcuts.preferences')
        assert 'shortcuts.close' not in host.workspace()['widgets']
        host.click('settings.developerTools')
        width_zh = host.workspace()['widgets']['menu.View'][2]
        choose_language(host, 1)
        width_en = host.workspace()['widgets']['menu.View'][2]
        assert width_en != width_zh, 'Language change must reach the menu bar'
        assert not host.workspace()['uiErrors'] and host.query('document.contentHash') == original

    # Reopen the exact persisted preferences in an isolated process with its own logs.
    shutil.copytree(root / 'standard/config', root / 'developer/config',
                    ignore=shutil.ignore_patterns('logs'))
    with EditorHost(executable, project, root / 'developer', startup_timeout=120) as host:
        assert host.workspace()['settings']['editor.language']['value'] == 1
        host.click('menu.View')
        assert 'panel.ui-catalog' in host.workspace()['widgets']
        host.screenshot('experience-window-en')
        host.click('panel.ui-catalog')
        assert host.workspace()['panels']['ui-catalog']['open']
        host.click('menu.Edit')
        host.click('menu.preferences')
        choose_language(host, 0)
        assert host.workspace()['widgets']['menu.View'][2] == width_zh
        if open_tutorial:
            host.click('menu.Help')
            host.click('menu.interface')
            host.click('tab.console')
            logs = host.workspace()['consoleView']['visible']
            assert any('已打开本地教程' in row['text'] and tutorial.as_posix() in row['text'].replace('\\', '/')
                       for row in logs), logs
        assert not host.workspace()['uiErrors'] and host.query('document.contentHash') == original
    return dict(developerOptIn=True, studyHidden=True, assistanceSettings=True,
                shortcutDialog=True, tutorialSystemOpen=open_tutorial, language=[0, 1, 0])


def run(executable, output, open_tutorial):
    root = output / ('run-' + uuid.uuid4().hex[:8])
    shutil.copytree(engine_paths.ROOT / 'assets_public/scene_inspector', root / 'game',
                    ignore=shutil.ignore_patterns('.azure'))
    project = root / 'game/project.azureproject'
    menus = check_menus(executable, project, root, open_tutorial)
    summary = dict(passed=True, executable=str(executable), root=str(root), menus=menus,
                   input='Dear ImGui replay', physicalInput=False)
    report = json.dumps(summary, indent=2, ensure_ascii=False)
    (root / 'summary.json').write_text(report, encoding='utf-8')
    (output / 'latest.json').write_text(report, encoding='utf-8')
    print(report)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--open-tutorial', action='store_true',
                        help='Launch the system viewer for the interface tutorial')
    args = parser.parse_args()
    run(args.executable.resolve(), args.output.resolve(), args.open_tutorial)
