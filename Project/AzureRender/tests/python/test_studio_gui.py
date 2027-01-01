"""Windows Release window checks for the Studio shell and its registered tools."""
import argparse
import json
import shutil
import time
import uuid
from pathlib import Path

import engine_paths
from editor_test_host import EditorWindow
from studio_window_menu import StudioHost, open_plugin_panel
from test_editor_publish_receipt import screenshot
from test_editor_experience import native_key, press

MENUS = ('File', 'Edit', 'Assets', 'GameObject', 'Component', 'View', 'Help')
STANDARD = {'outliner', 'inspector', 'viewport', 'assets', 'console'}


def project_copy(source, root):
    shutil.copytree(engine_paths.ROOT / source, root, ignore=shutil.ignore_patterns('.azure', '*.pending'))
    return root / 'project.azureproject'


def require(host, *keys):
    state = host.workspace()
    missing = set(keys) - state['widgets'].keys()
    assert not missing, (missing, sorted(state['widgets']))
    assert not state['uiErrors'], state['uiErrors']
    return state


def title(host):
    window = EditorWindow(host.process.pid)
    assert window.find(), 'Missing native editor window'
    actual = window.title()
    assert actual == host.workspace()['windowTitle']
    return actual


def verify_default(host):
    state = require(host, *('menu.' + name for name in MENUS), 'assets.search', 'status.console',
                    'play', 'pause', 'step', 'play.options', 'menu.commands', 'mode.Hand', 'gizmo.snap')
    panels = state['panels']
    assert {k for k, v in panels.items() if v['open']} == STANDARD, panels
    for key, title_text in dict(viewport='Scene', outliner='Hierarchy', inspector='Inspector',
                                assets='Project', console='Console', environment='Lighting',
                                build='Build Settings', **{'render-graph': 'Render Graph'}).items():
        assert panels[key]['title'] == title_text + '###' + key, panels[key]
    assert 'menu.Tools' not in state['widgets']
    assert all(panels[k]['docked'] for k in STANDARD)
    assert panels['assets']['selected'] and not panels['console']['selected'], panels
    assert panels['assets']['rect'] == panels['console']['rect'], panels
    widgets = state['widgets']
    positions = [widgets['menu.' + name][0] for name in MENUS]
    assert positions == sorted(positions) and positions[0] < 24, positions
    assert not {'save', 'build', 'stop', 'simulate'} & widgets.keys()
    x, y, width, height = widgets['status.console']
    assert x <= 1 and width >= 1918 and y + height >= 1079, widgets['status.console']
    left = widgets['play'][0]
    right = sum(widgets['step'][::2])
    assert abs((left + right - width) / 2) <= 2, (left, right, width)
    assert height == 24 and panels['viewport']['rect'][1] == 28 + 38
    for key in MENUS:
        _, top, _, h = widgets['menu.' + key]
        assert abs(top + h / 2 - 14) <= 1, (key, top, h)
    for group in (('mode.Hand', 'mode.Move', 'mode.Rotate', 'mode.Scale'), ('play', 'play.options', 'pause', 'step')):
        for key in group:
            assert widgets[key][1::2] == [34, 26], (key, widgets[key])
        for a, b in zip(group, group[1:]):
            assert widgets[a][0] + widgets[a][2] == widgets[b][0], (a, b, widgets[a], widgets[b])
    assert widgets['mode.Move'][2] >= 48
    assert widgets['gizmo.pivot'][0] - sum(widgets['mode.Scale'][::2]) == 10
    assert widgets['mode.Hand'][0] == width - sum(widgets['toolbar.layout'][::2]) == 10
    assert sum(widgets['gizmo.options'][::2]) < left < right < widgets['menu.commands'][0]
    assert sum(widgets['menu.commands'][::2]) < widgets['toolbar.layout'][0]
    assert 20 <= widgets['assets.search'][3] <= 22, widgets['assets.search']
    vx, vy, vw, vh = panels['viewport']['rect']
    coverage = vw * vh / (width * (y + height))
    assert coverage >= .60, (coverage, panels)
    assert panels['outliner']['rect'][0] < vx < panels['inspector']['rect'][0]
    assert vy + vh <= panels['assets']['rect'][1] + 1
    image = state['image']
    image_share = image['width'] * image['height'] / (width * (y + height))
    assert image_share >= .60, (image_share, image)
    return dict(viewportShare=coverage, imageShare=image_share, dock=panels['viewport']['rect'], nativeTitle=title(host))


def white_stroke(background, opacity):
    # The editor decodes the vertex colour before blending on the sRGB swapchain.
    # ImGui also quantizes the stroke opacity to a single byte.
    alpha = round(opacity * 255) / 255
    def blend(channel):
        encoded = channel / 255
        linear = ((encoded + .055) / 1.055) ** 2.4 if encoded > .04045 else encoded / 12.92
        composite = alpha + (1 - alpha) * linear
        return round(255 * (1.055 * composite ** (1 / 2.4) - .055))
    return tuple(blend(channel) for channel in background)


def check_colors(host, image):
    from PIL import Image
    controls = host.workspace()['widgets']
    with Image.open(image) as source:
        pixels = source.convert('RGB')
    assert pixels.getpixel((2, 46)) == (29, 31, 36)
    assert pixels.getpixel((2, 65)) == (18, 20, 24)
    assert pixels.getpixel((2, 64)) == (29, 31, 36)
    for key, color in [('gizmo.pivot', (47, 50, 57)), ('menu.commands', (24, 26, 30)),
                       ('toolbar.layout', (47, 50, 57)), ('mode.Move', (43, 108, 176)),
                       ('outliner.create', (47, 50, 57)), ('outliner.search', (24, 26, 30)),
                       ('assets.search', (24, 26, 30))]:
        x, y, w, h = controls[key]
        # Sample the straight edge separately from the fill, clear of the glyphs.
        for offset in (0, 2):
            expected = color
            if not offset and key in ('menu.commands', 'outliner.search', 'assets.search'):
                expected = white_stroke(color, .10)
            actual = pixels.getpixel((round(x + offset), round(y + h / 2)))
            assert max(abs(a - b) for a, b in zip(actual, expected)) <= 1, (key, offset, actual, expected)


def check_inspector(host):
    from PIL import Image
    host.click('node.asset-a')
    shot = screenshot(host, 'studio-inspector')
    state = require(host, 'inspector.visible', 'component.add', 'script.attach-picker')
    widgets = state['widgets']
    x, _, width, _ = state['panels']['inspector']['rect']
    with Image.open(shot) as source:
        pixels = source.convert('RGB')
    pixels.crop((0, 0, pixels.width, 66)).save(shot.with_name('studio-toolbar.png'))
    pixels.crop((int(x), 66, pixels.width, pixels.height - 24)).save(shot.with_name('studio-properties.png'))
    stripes = ((196, 77, 77), (79, 163, 98), (74, 131, 196))
    prev = widgets['component.azure.transform']
    for name in ('translation', 'rotation', 'scale'):
        slots = [widgets[f'axis.value.azure.transform.{name}.{i}'] for i in range(3)]
        assert len({(y, w, h) for _, y, w, h in slots}) == 1, slots
        assert 0 <= slots[0][1] - prev[1] - prev[3] <= 8, (slots, prev)
        prev = slots[0]
        assert abs(slots[0][0] - x - 14 - (width - 28) * .34) <= 2, (width, slots)
        for slot, stripe in zip(slots, stripes):
            sx, sy, w, h = map(round, slot)
            assert x <= sx < sx + w <= x + width
            row = [pixels.getpixel((sx + offset, sy + h // 2)) for offset in range(w)]
            assert stripe in row[:6] and stripe not in row[6:], (slot, stripe, row[:6])
            assert row[0] != (24, 26, 30) and row[-2] == (24, 26, 30), (slot, row)
    add, script = widgets['component.add'], widgets['script.attach-picker']
    assert add[::2] == script[::2] and script[1] == add[1] + add[3] + 12
    assert abs(add[0] + add[2] / 2 - (x + width / 2)) <= 1
    assert abs(add[2] / (width - 12) - .76) <= .01
    assert pixels.getpixel((round(add[0] + 4), round(add[1] + add[3] / 2))) == (43, 108, 176)
    search = 'inspector.search'
    left, top, _, h = widgets[search]
    edge = round(left), round(top + h / 2)
    states = [pixels.getpixel(edge)]
    host.call('input', event=dict(action='mouse', target=search, down=False))
    host.frames()
    with Image.open(screenshot(host, 'studio-hover', keep_pointer=True)) as hover:
        states.append(hover.convert('RGB').getpixel(edge))
    host.click(search)
    with Image.open(screenshot(host, 'studio-focus', keep_pointer=True)) as focus:
        states.append(focus.convert('RGB').getpixel(edge))
    for actual, alpha in zip(states, (.10, .18)):
        expected = white_stroke((24, 26, 30), alpha)
        assert max(abs(a - b) for a, b in zip(actual, expected)) <= 1, states
    assert states[-1] == (43, 108, 176), states
    host.click('inspector.visible')
    box = widgets['inspector.visible']
    assert box[2] == box[3] and abs(box[0] - prev[0]) <= 1, box
    assert abs(widgets['name'][0] - box[0]) <= 1, (widgets['name'], box)
    assert abs(widgets['name'][0] + widgets['name'][2] - x - width + 15) <= 1
    bounds = tuple(round(v) for v in (box[0], box[1], box[0] + box[2], box[1] + box[3]))
    checked = pixels.crop(bounds)
    assert checked.getpixel((3, 3)) == (43, 108, 176)
    assert any(checked.getpixel((u, v)) == (255, 255, 255)
               for u in range(checked.width) for v in range(checked.height))
    with Image.open(screenshot(host, 'studio-unchecked')) as changed:
        unchecked = changed.convert('RGB').crop(bounds)
    assert unchecked.getpixel((3, 3)) == (24, 26, 30)
    assert unchecked.getpixel((0, unchecked.height // 2)) == states[0]
    host.edit('history.undo')
    host.frames(2)
    assert host.workspace()['undoCount'] == state['undoCount']
    return dict(shot=str(shot), transformRows=3, axisStripes=9, addWidth=add[2],
                searchEdges=states, checkboxToggle=True)


def menus(host):
    normal = verify_default(host)
    assert normal['nativeTitle'] == 'Scene Inspector - inspection — Azure Studio'
    check_colors(host, screenshot(host, 'studio-default'))
    host.click('assets.expand')
    require(host, 'assets.collapse', 'assets.grid', 'directory.assets:/')
    host.click('assets.collapse')
    host.frames(12)
    assert verify_default(host)['dock'] == normal['dock']
    host.click('menu.File')
    require(host, 'menu.Projects', 'menu.Open', 'menu.recent', 'save', 'menu.save-all', 'build', 'menu.exit')
    host.screenshot('studio-file')
    press(host, 'Escape')
    host.click('menu.Edit')
    require(host, 'menu.Undo', 'menu.Redo', 'menu.copy', 'menu.paste', 'menu.duplicate', 'menu.delete',
            'menu.preferences', 'menu.project-settings')
    press(host, 'Escape')
    host.click('menu.Assets')
    require(host, 'menu.assets.new', 'menu.assets.import', 'menu.assets.reimport', 'menu.assets.reveal')
    host.click('menu.assets.new')
    require(host, 'asset.new.material', 'asset.new.level', 'asset.new.prefab', 'asset.new.script')
    host.screenshot('studio-assets-menu')
    press(host, 'Escape')
    press(host, 'Escape')
    host.click('node.observer')
    host.click('menu.Component')
    categories = [k for k in host.workspace()['widgets'] if k.startswith('menu.component.')]
    assert 0 < len(categories) <= 8, categories
    host.click('menu.component.Effects')
    require(host, 'menu.component.Effects/Screen Effects')
    assert 'component.add.azure.screen-glitch' not in host.workspace()['widgets']
    host.click('menu.component.Effects/Screen Effects')
    require(host, 'component.add.azure.screen-glitch')
    previous = host.workspace()['undoCount']
    host.click('component.add.azure.screen-glitch')
    assert host.workspace()['undoCount'] == previous + 1
    host.click('menu.Edit')
    host.click('menu.Undo')
    assert host.workspace()['undoCount'] == previous
    host.click('menu.Component')
    host.click('menu.component.Rendering')
    options = [k for k in host.workspace()['widgets'] if k.startswith('component.add.')]
    assert 0 < len(options) <= 8, options
    host.screenshot('studio-components')
    # Pick a real optional component and undo it through the menu.
    option = 'component.add.azure.object-shadow'
    assert option in options, options
    previous = host.workspace()['undoCount']
    host.click(option)
    assert host.workspace()['undoCount'] == previous + 1
    host.click('menu.Edit')
    host.click('menu.Undo')
    assert host.workspace()['undoCount'] == previous
    host.click('menu.GameObject')
    require(host, 'preset.empty', 'menu.objects.geometry', 'menu.objects.lights', 'menu.objects.cameras',
            'menu.objects.ui', 'menu.objects.prefabs')
    host.click('menu.objects.geometry')
    require(host, 'preset.plane', 'preset.cube', 'preset.sphere')
    host.screenshot('studio-objects')
    # The parent stays open while its submenu is visible.
    host.click('preset.empty')
    assert title(host) == 'Scene Inspector - inspection • — Azure Studio'
    host.click('menu.File')
    host.click('menu.save-all')
    require(host, 'toast.saved-all')
    assert title(host) == normal['nativeTitle']
    host.click('menu.Edit')
    host.click('menu.duplicate')
    duplicate = host.workspace()
    assert duplicate['dirty'] and duplicate['selectedName']
    for down in (True, False):
        host.call('input', event=dict(action='key', key='S', down=down, ctrl=down, shift=down))
        host.frames(3)
    assert not host.workspace()['dirty'] and title(host) == normal['nativeTitle']
    host.click('menu.File')
    host.click('build')
    assert host.workspace()['panels']['build']['selected']
    host.click('tab.viewport')
    host.click('menu.View')
    tools = require(host, 'menu.packages')
    assert not any(k.startswith('menu.tools.') for k in tools['widgets'])
    host.click('menu.packages')
    if 'packages.close' in host.workspace()['widgets']:
        host.click('packages.close')
    else:
        assert host.workspace()['panels']['package-manager']['open']
        host.click('tab.viewport')
    host.click('menu.View')
    require(host, 'menu.window.general', 'menu.window.render', 'menu.window.layout')
    host.click('menu.window.layout')
    require(host, 'layout.authoring', 'layout.debugging', 'layout.workbench', 'menu.Reset Layout')
    host.screenshot('studio-layout')
    host.click('layout.authoring')
    verify_default(host)
    host.click('menu.Help')
    require(host, 'menu.interface', 'menu.about', 'menu.shortcuts')
    host.click('menu.interface')
    require(host, 'guide.local', 'guide.close')
    host.screenshot('studio-guide')
    host.click('guide.close')
    assert 'guide.close' not in host.workspace()['widgets']
    host.click('menu.Help')
    host.click('menu.about')
    host.click('about.close')
    return normal


def multi_save(host, project):
    host.click('menu.Assets')
    host.click('menu.assets.new')
    host.click('asset.new.level')
    new_level = next(row for row in host.edit('assets.catalog', type='level')
                     if row['path'] == 'assets:/NewLevel.azurelevel')
    host.edit('node.select', id='asset-a')
    host.edit('node.rename', value='Saved from inactive tab')
    host.edit('document.open', path=new_level['id'])
    host.frames(12)
    assert title(host) == 'Scene Inspector - NewLevel — Azure Studio'
    host.click('menu.GameObject')
    host.click('preset.empty')
    state = host.workspace()
    assert len(state['documents']) == 2 and all(doc['dirty'] for doc in state['documents']), state['documents']
    assert title(host) == 'Scene Inspector - NewLevel • — Azure Studio'
    host.click('menu.File')
    host.click('menu.save-all')
    after = require(host, 'toast.saved-all')
    assert not any(doc['dirty'] for doc in after['documents'])
    scene_dir = project.parent / 'assets'
    assert 'Saved from inactive tab' in (scene_dir / 'inspection.azurelevel').read_text(encoding='utf-8')
    assert state['selectedName'] in (scene_dir / 'NewLevel.azurelevel').read_text(encoding='utf-8')
    host.click('document.tab.inspection.azurelevel')
    assert title(host) == 'Scene Inspector - inspection — Azure Studio'
    return dict(dirtyBefore=2, dirtyAfter=0, saved=['inspection.azurelevel', 'NewLevel.azurelevel'])


def controls(host):
    for name, value in [('Hand', 3), ('Rotate', 1), ('Scale', 2), ('Move', 0)]:
        host.click('mode.' + name)
        assert host.workspace()['gizmoMode'] == value
    host.click('toolbar.layout')
    require(host, 'layout.authoring', 'layout.debugging', 'layout.workbench', 'menu.Reset Layout')
    host.click('layout.debugging')
    assert host.workspace()['preset'] == 'debugging'
    host.click('toolbar.layout')
    host.click('layout.authoring')
    host.frames(8)
    host.click('gizmo.pivot')
    assert host.workspace()['gizmoPivot'] == 'bounds'
    host.click('gizmo.pivot')
    assert host.workspace()['gizmoPivot'] == 'active'
    host.click('gizmo.space')
    assert host.workspace()['gizmoSpace'] == 'local'
    host.click('gizmo.snap')
    assert host.workspace()['settings']['editor.gizmo.snap']['value']
    host.click('gizmo.options')
    require(host, 'editor.gizmo.moveStep', 'editor.gizmo.rotateStep', 'editor.gizmo.scaleStep')
    press(host, 'Escape')
    host.click('play')
    assert 'play' not in require(host, 'stop', 'pause', 'step')['widgets']
    host.screenshot('studio-play')
    host.click('gizmo.pivot')
    assert host.workspace()['gizmoPivot'] == 'active'
    host.click('pause')
    paused = require(host, 'resume')['previewSteps']
    host.click('step')
    assert host.workspace()['previewSteps'] == paused + 1
    host.click('resume')
    host.click('stop')
    host.click('play.options')
    host.click('simulate')
    assert require(host, 'stop')['previewMode'] == 'simulate'
    host.click('stop')
    native_key(host, 'K', ctrl=True)
    require(host, 'palette.search')
    host.screenshot('studio-search')
    press(host, 'Escape')
    host.click('menu.commands')
    require(host, 'palette.search')
    press(host, 'Escape')
    # Fail through the real edit registry, then compare the bottom bar with the unfiltered log.
    previous = host.workspace()['status']['errors']
    host.edit('node.create-preset', passed=False, preset='invalid-preset')
    host.frames()
    status = require(host, 'status.console')['status']
    assert status['errors'] > previous and status['level'] == 'error', status
    assert status['message'] and '\n' not in status['message']
    for offset in (-935, 0, 930):
        host.click('status.console', offset=[offset, 0])
        state = require(host, 'console.search')
        assert state['panels']['console']['selected'] and state['panels']['console']['focused'], state['panels']['console']
        rows = state['consoleView']['visible']
        assert sum(row['level'] == 'error' for row in rows) == state['status']['errors']
        assert sum(row['level'] == 'warning' for row in rows) == state['status']['warnings']
        host.click('tab.assets')
    host.click('menu.View')
    host.click('menu.window.general')
    host.click('panel.console')
    assert not host.workspace()['panels']['console']['open']
    host.click('status.console')
    state = require(host, 'console.search')
    assert state['panels']['console']['selected']
    host.screenshot('studio-console')
    return status


def wait_for_saved_asset(host, before):
    # A clean title can precede the asynchronous directory refresh. Wait for
    # its revision before submitting the next versioned command.
    deadline = time.monotonic() + 5
    while True:
        current = json.loads(host.query('document.version'))
        assert current['documentId'] == before['documentId']
        assert current['contentHash'] == before['contentHash'], (before, current)
        if current['revision'] > before['revision']:
            return current['revision']
        assert time.monotonic() < deadline, ('Asset refresh after saving UI document', before, current)
        host.frames(3)


def plugins(host, project, starter):
    state = host.workspace()
    groups = state['toolGroups']
    entries = json.loads(starter.read_text(encoding='utf-8'))['plugins']
    expected = {item if isinstance(item, str) else item['id'] for item in entries}
    assert len(expected) == 4 and set(groups) == set(state['plugins']) == expected, (expected, groups)
    assert 'story-writing' in groups['narrative'] and 'ui-inspector' in groups['ui-editor']
    assert all(not state['panels'][panel]['open'] for group in groups.values() for panel in group)
    labels = {panel: state['panels'][panel]['title'] for group in groups.values() for panel in group}
    assert labels['ui-inspector'].startswith('UI Inspector###'), labels
    host.click('node.director')
    heading, action = 'component.azure.game-ui', 'component.open.azure.game-ui'
    card = require(host, heading, action, 'reference.combo.azure.game-ui.asset')
    x, _, width, _ = card['panels']['inspector']['rect']
    row = card['widgets'][heading]
    button = card['widgets'][action]
    assert 0 <= button[1] - row[1] - row[3] <= 6, (row, button)
    assert abs(button[0] - x - 14) <= 1 and abs(button[2] - width + 29) <= 1, (width, button)
    screenshot(host, 'studio-component')
    host.click(heading)
    assert action not in host.workspace()['widgets']
    host.click(heading)
    require(host, action, 'reference.combo.azure.game-ui.asset')
    host.click('menu.View')
    require(host, *('menu.window.' + item for item in
                    ('general', 'render', 'animation', 'audio', 'ui', 'narrative', 'effects', 'analysis', 'layout')))
    host.click('menu.window.ui')
    require(host, *('panel.' + panel for panel in groups['ui-editor']))
    host.screenshot('studio-tools')
    host.click('panel.ui-inspector')
    assert host.workspace()['panels']['ui-inspector']['open']
    # A plugin document can be the only pending write. Its title and Save commands
    # must agree with the document guard even while the scene itself is clean.
    hud = starter.parent / 'assets/hud.rml'
    original = hud.read_bytes()
    clean_title = title(host)
    saved_revisions = []
    for px, command in ((5, 'menu.save-all'), (7, 'save')):
        host.edit('ui.select', id='status-bar')
        host.edit('ui.patch', styles={'border-radius': f'{px}px'})
        host.frames()
        pending = host.edit('document.dirty')
        assert pending['pluginCount'] == 1 and pending['sceneCount'] == 0, pending
        assert hud.read_bytes() == original
        assert title(host) == clean_title.replace(' — Azure Studio', ' • — Azure Studio')
        before = json.loads(host.query('document.version'))
        host.click('menu.File')
        host.click(command)
        require(host, 'toast.saved-all' if command == 'menu.save-all' else 'toast.saved')
        assert not host.edit('document.dirty')['count'] and title(host) == clean_title
        changed = hud.read_bytes()
        assert changed != original and f'{px}px'.encode() in changed
        saved_revisions.append(wait_for_saved_asset(host, before))
        original = changed
    host.edit('project.open', path=str(project))
    host.frames(12)
    host.click('menu.View')
    state = require(host, 'menu.packages')
    assert not state['toolGroups'] and not state['plugins']
    assert not any(k.startswith('menu.tools.') for k in state['widgets'])
    assert 'ui-inspector' not in state['panels']
    return dict(groups=groups, labels=labels, componentButton=button, pluginSave=['all', 'active'],
                refreshedRevisions=saved_revisions)


def panel_docks(executable, root):
    project = project_copy('examples/empty-3d', root / 'dock-project')
    manifest = json.loads(project.read_bytes())
    manifest['plugins'] = ['narrative', 'ui-editor', 'animator-graph', 'material-graph', 'audio-mixer']
    project.write_text(json.dumps(manifest), encoding='utf-8')
    slots = {}

    def check_slot(host, panel, anchor):
        state = require(host, 'tab.' + panel, 'tab.' + anchor)
        tab, neighbor = (state['panels'][key] for key in (panel, anchor))
        assert tab['open'] and tab['docked'] and tab['selected'], (panel, tab)
        assert tab['rect'] == neighbor['rect'], (panel, tab, neighbor)
        assert not neighbor['selected'], (panel, anchor)
        return tab['rect']

    with StudioHost(executable, project, root / 'docks', startup_timeout=90) as host:
        from PIL import Image
        initial = host.workspace()['panels']
        scene = initial['viewport']['rect']
        project_rect = initial['assets']['rect']
        for panel in ('story-writing', 'animator-graph', 'material-graph', 'ui-hierarchy', 'audio-mixer', 'animation'):
            bottom = panel in ('audio-mixer', 'animation')
            if panel == 'animation':
                host.click('menu.View')
                host.click('menu.window.animation')
                host.click('panel.animation')
            else:
                open_plugin_panel(host, panel)
            host.frames()
            shot = screenshot(host, 'dock-' + panel)
            rect = check_slot(host, panel, 'assets' if bottom else 'viewport')
            state = host.workspace()
            x, y, w, h = map(round, state['widgets']['tab.' + panel])
            with Image.open(shot) as image:
                pixels = image.convert('RGB')
                # The one-pixel highlight sits between the recessed rail and the panel surface.
                strip = [pixels.getpixel((x + w // 2, y + offset)) for offset in (0, 1, 2)]
                assert strip == [(24, 26, 30), (43, 108, 176), (36, 38, 43)], (panel, strip)
            if bottom:
                assert rect == state['panels']['console']['rect'] and rect[3] > project_rect[3]
                if panel == 'audio-mixer':
                    require(host, 'audio.BGM.quick', 'audio.guide')
            else:
                assert rect == scene, (panel, rect, scene)
            slots[panel] = rect

        host.click('tab.assets')
        host.frames()
        assert check_slot(host, 'assets', 'console') == project_rect
        # Changing the splitter by hand opts out of automatic tool heights.
        for dy, down in [(0, False), (0, True), (-40, True), (-40, False)]:
            height = host.workspace()['panels']['assets']['rect'][3]
            host.call('input', event=dict(action='mouse', target='panelrect.assets',
                                         offset=[0, -height / 2 - 1 + dy], down=down))
            host.frames(4)
        resized = check_slot(host, 'assets', 'console')
        assert resized[3] >= project_rect[3] + 35, (project_rect, resized)
        host.click('tab.audio-mixer')
        assert check_slot(host, 'audio-mixer', 'assets') == resized
        host.click('tab.assets')

        # A user drag must take priority over the default on the following frames and on restart.
        host.click('tab.ui-hierarchy')
        for target, down in [('tab.ui-hierarchy', False), ('tab.ui-hierarchy', True),
                             ('panelrect.inspector', True), ('panelrect.inspector', True), ('panelrect.inspector', False)]:
            host.call('input', event=dict(action='mouse', target=target, down=down))
            host.frames(4)
        check_slot(host, 'ui-hierarchy', 'inspector')
    shutil.copytree(root / 'docks/config', root / 'restored/config')
    with StudioHost(executable, project, root / 'restored', startup_timeout=90) as host:
        host.frames(12)
        host.click('tab.ui-hierarchy')
        check_slot(host, 'ui-hierarchy', 'inspector')
        host.click('tab.audio-mixer')
        assert check_slot(host, 'audio-mixer', 'assets') == resized
        host.click('toolbar.layout')
        host.click('menu.Reset Layout')
        host.frames(12)
        open_plugin_panel(host, 'ui-hierarchy')
        check_slot(host, 'ui-hierarchy', 'viewport')
        open_plugin_panel(host, 'audio-mixer')
        check_slot(host, 'audio-mixer', 'assets')
    return slots


def run(executable, output, only):
    root = output / ('run-' + uuid.uuid4().hex[:8])
    project = project_copy('assets_public/scene_inspector', root / 'project')
    summary = dict(root=str(root), executable=str(executable))
    if only in (None, 'menus', 'controls'):
        with StudioHost(executable, project, root / 'studio', startup_timeout=90) as host:
            if only != 'controls':
                summary['menus'] = menus(host)
            if only != 'menus':
                summary['controls'] = controls(host)
            if only != 'controls':
                summary['saveAll'] = multi_save(host, project)
    if only in (None, 'inspector'):
        with StudioHost(executable, project, root / 'inspector', startup_timeout=90) as host:
            summary['inspector'] = check_inspector(host)
    if only in (None, 'plugins'):
        starter = project_copy('examples/studio-starter', root / 'starter')
        with StudioHost(executable, starter, root / 'packages', startup_timeout=90) as host:
            summary['plugins'] = plugins(host, project, starter)
    if only in (None, 'docks'):
        summary['docks'] = panel_docks(executable, root)
    report = json.dumps(summary, indent=2, ensure_ascii=False)
    (root / 'summary.json').write_text(report, encoding='utf-8')
    (output / 'latest.json').write_text(report, encoding='utf-8')
    print(report)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--only', choices=('menus', 'controls', 'plugins', 'docks', 'inspector'))
    args = parser.parse_args()
    run(args.executable.resolve(), args.output.resolve(), args.only)
