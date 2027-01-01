"""Catch discarded ImGui actions and replay menu commands in a clean editor window."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import uuid

import engine_paths
from editor_test_host import EditorHost
from test_studio_gui import project_copy, require, title
from test_editor_experience import press


CLICK = re.compile(r'\b(?:ImGui::(?:[A-Za-z]*Button|Selectable|MenuItem)|ui::(?:button|toolbarButton|iconButton))\s*\(')
DISCARDED = re.compile(r'(?:^|[;{}]|\belse)\s*(?:\(void\)\s*|static_cast<void>\s*\(\s*)?$')


def sources():
    """Only the core shell, shared widgets and panels owned by this test."""
    root = engine_paths.ROOT / 'src'
    for name in ('editor/projects', 'editor/shell', 'editor/panels', 'ui'):
        for path in sorted((root / name).rglob('*')):
            if path.suffix in ('.cpp', '.hpp', '.h', '.inc') and not path.name.startswith('NodeGraph'):
                yield path
    for name in ('EditorWorkspace', 'EditorWorkspaceUI', 'EditorSession', 'ImGuiEditorLayer'):
        yield from sorted((root / 'editor').glob(name + '.*'))


def audit():
    # A mouse-down or drag target may read the last item's state instead of the
    # return value. Only accept the handler before the next clickable widget.
    counts = Counter()
    events = []
    issues = []
    files = 0
    for path in sources():
        files += 1
        code = path.read_text(encoding='utf-8')
        calls = list(CLICK.finditer(code))
        for i, call in enumerate(calls):
            counts[call.group(0).rstrip('( ')] += 1
            if not DISCARDED.search(code[:call.start()].rstrip()[-160:]):
                continue
            location = f'{path.relative_to(engine_paths.ROOT).as_posix()}:{code.count(chr(10), 0, call.start()) + 1}'
            stop = calls[i + 1].start() if i + 1 < len(calls) else len(code)
            after = code[call.end():stop].split(';', 1)[-1]
            if re.search(r'\b(?:selectionClick|ImGui::IsItem(?:Clicked|Active|Activated|Deactivated))\s*\(',
                         '\n'.join(after.splitlines()[:5])):
                events.append(location)
            else:
                issues.append(location)
    assert counts['ui::button'] and counts['ImGui::MenuItem'], 'Missing UI sources'
    assert not issues, f'Discarded clicks at {issues}'
    return dict(files=files, sites=sum(counts.values()), controls=counts, itemEvents=events, unhandled=issues)


def menu_checks(host):
    def choose(*keys):
        for key in keys:
            require(host, key)
            host.click(key)
        return host.workspace()

    initial = require(host, 'node.asset-a')
    count = initial['nodeCount']
    clean = title(host)
    host.click('node.asset-a')
    choose('menu.Edit', 'menu.copy')
    pasted = choose('menu.Edit', 'menu.paste')
    assert pasted['nodeCount'] == count + 1 and pasted['activeSelection'] != 'asset-a'
    assert ' • — Azure Studio' in title(host)
    for operation, offset in [('menu.delete', 0), ('menu.Undo', 1), ('menu.Redo', 0)]:
        state = choose('menu.Edit', operation)
        assert state['nodeCount'] == count + offset, operation
    choose('menu.File', 'save')
    require(host, 'toast.saved')
    assert title(host) == clean
    for submenu, items in [('general', ['outliner', 'inspector', 'assets', 'console', 'viewport']),
                           ('render', ['environment', 'render-graph']),
                           ('analysis', ['gameplay-debug', 'capture']), ('animation', ['animation'])]:
        menu = choose('menu.View', 'menu.window.' + submenu)
        panels = {key[6:] for key in menu['widgets'] if key.startswith('panel.')}
        assert set(items) <= panels and len(panels) <= 8, panels
        target = items[0]
        before = menu['panels'][target]['open']
        assert choose('panel.' + target)['panels'][target]['open'] != before
        restored = choose('menu.View', 'menu.window.' + submenu, 'panel.' + target)
        assert restored['panels'][target]['open'] == before
    for layout in ('debugging', 'workbench', 'authoring'):
        choose('menu.View', 'menu.window.layout', 'layout.' + layout)
        host.frames(12)
        assert host.workspace()['preset'] == layout
    choose('menu.View', 'menu.window.general', 'panel.inspector')
    choose('menu.View', 'menu.window.layout', 'menu.Reset Layout')
    host.frames(12)
    assert require(host, 'assets.search')['panels']['inspector']['open']
    assert host.workspace()['panels']['assets']['selected']
    return dict(clipboard=True, deleteUndoRedo=True, save=True, panelToggles=True, layouts=3, reset=True)


def asset_checks(host):
    host.click('assets.expand')
    host.click('assets.grid')
    state = require(host, 'assets.collapse')
    assert state['contentView']['grid']
    identity = next(row['id'] for row in state['visibleAssets'] if row['type'] == 'model')
    widget = 'asset.' + identity
    # Above the caption, inside the image, regardless of asynchronous thumbnail readiness.
    host.click(widget, offset=[0, -20])
    picked = host.workspace()
    assert picked['contentNavigation']['selected'] == [identity], 'Click on the thumbnail was ignored'
    assert picked['widgets'][widget][3] > 60, picked['widgets'][widget]
    widths = [picked['widgets']['asset.' + item['id']][2] for item in picked['visibleAssets']]
    assert len(widths) >= 3 and min(widths) >= 96 and max(widths) - min(widths) <= 2, widths
    host.call('input', event=dict(action='mouse', target='menu.Help', down=False, offset=[140, 0]))
    host.frames()
    host.screenshot('thumbnail-selection')
    host.click(widget, button='right', offset=[0, -20])
    require(host, 'asset.advanced')
    press(host, 'Escape')
    host.click('assets.grid')
    listing = require(host, 'assets.collapse')
    assert not listing['contentView']['grid']
    row = next('asset.' + item['id'] for item in listing['visibleAssets'] if item['id'] != identity)
    assert listing['widgets'][row][2] > listing['panels']['assets']['rect'][2] / 2
    host.click(row, offset=[round(listing['widgets'][row][2] * .38), 0])
    assert host.workspace()['contentNavigation']['selected'] == [row[6:]]
    assert not host.workspace()['dirty']
    return dict(image=True, contextMenu=True, fullRow=True)


def run(executable, output):
    root = output / ('run-' + uuid.uuid4().hex[:8])
    report = {'inventory': audit()}
    project = project_copy('assets_public/scene_inspector', root / 'project')
    with EditorHost(executable, project, root / 'controls', startup_timeout=90) as host:
        report['menus'] = menu_checks(host)
        report['assets'] = asset_checks(host)
    data = json.dumps(report, ensure_ascii=False, indent=2)
    (output / 'latest.json').write_text(data, encoding='utf-8')
    print(data)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--executable', type=Path)
    p.add_argument('--output', type=Path)
    args = p.parse_args()
    if args.executable and args.output:
        run(args.executable.resolve(), args.output.resolve())
    elif args.executable or args.output:
        p.error('Supply both --executable and --output for window playback')
    else:
        print(json.dumps(audit(), ensure_ascii=False, indent=2))
