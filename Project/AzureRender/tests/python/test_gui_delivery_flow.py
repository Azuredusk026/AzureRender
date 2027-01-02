"""Exercise installed project creation, reopen, save and publishing via native UI input."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import ctypes
import hashlib
from ctypes import wintypes
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import secrets
from PIL import ImageGrab
from editor_test_host import EditorWindow
from validation_endpoint import exchange


class NativeUI:
    def __init__(self, executable, config, output, replay=False):
        self.output = output
        output.mkdir(parents=True, exist_ok=True)
        self.report = output / 'ui.json'
        self.report.unlink(missing_ok=True)
        self.actions = []
        self.last_state = {}
        self.replay = replay
        self.center_events = []
        self.center_input = output / 'center-input.json'
        self.endpoint_path = output / 'endpoint.json'
        self.endpoint_path.unlink(missing_ok=True)
        self.token = secrets.token_hex(32)
        self.log = (output / 'process.log').open('w', encoding='utf-8')
        env = dict(os.environ, AZURERENDER_EDITOR_CONFIG=str(config),
                   AZURERENDER_FOREGROUND_WINDOW='0' if replay else '1',
                   AZURERENDER_UI_OBSERVATION=str(self.report))
        env['PATH'] = str(Path(os.environ['SystemRoot']) / 'System32')
        env.pop('AZURERENDER_RESOURCE_ROOT', None)
        if replay:
            self.center_input.write_text('[]', encoding='utf-8')
            env.update(AZURERENDER_PROJECT_CENTER_UI_ACTIONS=str(self.center_input),
                       AZURERENDER_STARTUP_VALIDATION_ENDPOINT=str(self.endpoint_path),
                       AZURERENDER_STARTUP_VALIDATION_TOKEN=self.token, AZURERENDER_EDITOR_DPI='1')
        self.process = subprocess.Popen([str(executable)], cwd=output, env=env,
                                        stdout=self.log, stderr=self.log)
        self.window = EditorWindow(self.process.pid)
        self.window.user.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
        self.window.user.SetForegroundWindow.argtypes = [wintypes.HWND]
        self.window.user.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]
        self.window.user.GetCursorPos.argtypes = [ctypes.POINTER(wintypes.POINT)]
        self.cursor = wintypes.POINT()
        self.window.user.GetCursorPos(ctypes.byref(self.cursor))

    def state(self):
        try:
            self.last_state = json.loads(self.report.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            pass
        return self.last_state

    def until(self, predicate, timeout=45):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            state = self.state()
            if predicate(state):
                return state
            assert self.process.poll() is None, (self.process.returncode, self.output)
            time.sleep(.05)
        raise AssertionError(('UI wait timed out', self.state(), self.output))

    def __enter__(self):
        try:
            self.until(lambda s: s.get('phase') == 'ProjectCenter')
        except BaseException:
            self.__exit__(True)
            raise
        return self

    def post(self, message, wparam=0, lparam=0):
        assert self.window.find(), 'Owned window must exist'
        assert self.window.user.PostMessageW(self.window.handle, message, wparam, lparam)
        self.actions.append(dict(message=message, wparam=wparam, lparam=lparam))
        time.sleep(.08)

    def key(self, code, down=True):
        scan = self.window.user.MapVirtualKeyW(code, 0)
        self.post(0x100 if down else 0x101, code,
                  1 | (scan << 16) | (0 if down else (1 << 30) | (1 << 31)))

    def click(self, target):
        if target in ('save', 'build') and target not in self.state().get('widgets', {}):
            self.click('menu.File')
        if self.replay:
            return self.replay_click(target)
        state = self.until(lambda s: target in s.get('widgets', {}))
        panel = 'inspector' if target == 'name' else 'build' if target.startswith(('output.', 'install.', 'project.build')) else None
        if panel:
            for attempt in range(15):
                rect = state['widgets'][target]
                bounds = state['panels'][panel]['rect']
                if bounds[1] + 35 < rect[1] and rect[1] + rect[3] < bounds[1] + bounds[3] - 8:
                    break
                assert self.window.find()
                point = wintypes.POINT(int(bounds[0] + bounds[2] / 2), int(bounds[1] + bounds[3] / 2))
                assert self.window.user.ClientToScreen(self.window.handle, ctypes.byref(point))
                self.window.user.SetCursorPos(point.x, point.y)
                delta = -120 if rect[1] > bounds[1] + 35 else 120
                self.post(0x20A, (delta & 0xffff) << 16, (point.x & 0xffff) | ((point.y & 0xffff) << 16))
                time.sleep(.25); state = self.state()
            else:
                raise AssertionError(('Cannot scroll to widget', target, rect, bounds))
        rect = state['widgets'][target]
        x, y = int(rect[0] + rect[2] / 2), int(rect[1] + rect[3] / 2)
        assert self.window.find()
        self.window.user.SetForegroundWindow(self.window.handle)
        self.post(0x7)
        point = wintypes.POINT(x, y)
        assert self.window.user.ClientToScreen(self.window.handle, ctypes.byref(point))
        cursor_moved = bool(self.window.user.SetCursorPos(point.x, point.y))
        self.actions.append(dict(cursorMoved=cursor_moved))
        packed = (x & 0xffff) | ((y & 0xffff) << 16)
        self.post(0x200, 0, packed)
        self.post(0x201, 1, packed)
        self.post(0x202, 0, packed)
        time.sleep(.25)
        self.actions.append(dict(widget=target))

    def fill(self, target, text):
        from studio_dialog import choose_field
        if choose_field(self, target, text):
            return
        if self.replay:
            self.click(target)
            events = [dict(action='key', key='A', down=True, ctrl=True),
                      dict(action='key', key='A', down=False, ctrl=True),
                      dict(action='key', key='A', down=False, ctrl=False),
                      dict(action='text', text=text)]
            for event in events:
                if self.state()['phase'] == 'ProjectCenter': self.center_event(event)
                else: self.editor_event(event)
            return
        self.click(target)
        self.key(0x11); self.key(ord('A')); self.key(ord('A'), False); self.key(0x11, False)
        # WM_CHAR reaches the GLFW character callback and the ImGui input queue.
        for char in text:
            self.post(0x102, ord(char))
        time.sleep(.25)

    def snapshot(self, label):
        state = self.state()
        (self.output / (label + '.json')).write_text(json.dumps(state, ensure_ascii=False, indent=2), encoding='utf-8')
        assert self.window.find()
        if self.replay:
            try:
                # A desktop-backed client grab may contain an overlapping window.
                # Keep the structured observation even when no unobscured frame is available.
                window = self.window.handle
                if not self.unobscured(window):
                    raise OSError('Owned window is not fully visible')
                image = ImageGrab.grab(window=window)
                if not self.unobscured(window):
                    raise OSError('Owned window lost visibility during capture')
                image.save(self.output / (label + '.png'))
            except (TypeError, OSError) as error:
                self.actions.append(dict(screenshotUnavailable=str(error)))
            return
        self.window.user.SetForegroundWindow(self.window.handle)
        time.sleep(.3)
        rect = wintypes.RECT()
        self.window.user.GetWindowRect(self.window.handle, ctypes.byref(rect))
        try:
            ImageGrab.grab((rect.left, rect.top, rect.right, rect.bottom)).save(self.output / (label + '.png'))
        except OSError as error:
            self.actions.append(dict(screenshotUnavailable=str(error)))

    def unobscured(self, window):
        user = self.window.user
        user.GetForegroundWindow.restype = wintypes.HWND
        user.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
        user.GetWindow.restype = wintypes.HWND
        user.IsWindowVisible.argtypes = [wintypes.HWND]
        if user.GetForegroundWindow() != window or not user.IsWindowVisible(window) or user.IsIconic(window):
            return False
        rect = wintypes.RECT()
        if not user.GetWindowRect(window, ctypes.byref(rect)):
            return False
        seen = set()
        while window := user.GetWindow(window, 3):  # GW_HWNDPREV
            if window in seen:
                return False
            seen.add(window)
            if not user.IsWindowVisible(window) or user.IsIconic(window):
                continue
            other = wintypes.RECT()
            if not user.GetWindowRect(window, ctypes.byref(other)):
                return False
            if (min(rect.right, other.right) > max(rect.left, other.left) and
                    min(rect.bottom, other.bottom) > max(rect.top, other.top)):
                return False
        return True

    def close(self):
        assert self.window.find()
        self.window.close()
        assert self.process.wait(timeout=30) == 0

    def editor_event(self, event):
        endpoint = json.loads(self.endpoint_path.read_text(encoding='utf-8'))
        response = exchange(endpoint, self.token, dict(op='input', event=event))
        assert response['passed'], response
        response = exchange(endpoint, self.token, dict(op='wait-frames', frames=18))
        assert response['passed'], response
        self.actions.append(dict(replay=event))

    def center_event(self, event):
        frame = self.state()['frame'] + 24
        self.center_events.append(dict(frame=frame, **event))
        temporary = self.center_input.with_suffix('.pending')
        temporary.write_text(json.dumps(self.center_events, ensure_ascii=False), encoding='utf-8')
        deadline = time.monotonic() + 3
        while True:
            try:
                temporary.replace(self.center_input); break
            except PermissionError:
                if time.monotonic() >= deadline: raise
                time.sleep(.01)
        self.until(lambda s: s.get('phase') != 'ProjectCenter' or s.get('frame', 0) >= frame + 6)
        self.actions.append(dict(replay=event))

    def replay_click(self, target):
        state = self.until(lambda s: target in s.get('widgets', {}))
        if state['phase'] == 'ProjectCenter':
            self.center_event(dict(action='click', target=target))
            return
        panel = 'inspector' if target == 'name' else 'build' if target.startswith(('output.', 'install.', 'project.build')) else None
        if panel:
            for _ in range(20):
                state = self.state(); rect = state['widgets'][target]; bounds = state['panels'][panel]['rect']
                if bounds[1] + 25 < rect[1] and rect[1] + rect[3] < bounds[1] + bounds[3] - 8: break
                self.editor_event(dict(action='mouse', target='panelrect.' + panel, down=False))
                self.editor_event(dict(action='wheel', y=-2 if rect[1] > bounds[1] + 25 else 2))
            else: raise AssertionError(('Cannot scroll to widget', target, rect, bounds))
        self.editor_event(dict(action='mouse', target=target, down=False))
        self.editor_event(dict(action='click', target=target))

    def __exit__(self, *error):
        try:
            if self.process.poll() is None:
                if self.window.find(): self.window.close()
                try: self.process.wait(timeout=5)
                except subprocess.TimeoutExpired: self.process.terminate(); self.process.wait(timeout=10)
        finally:
            self.log.close()
            if not self.replay:
                self.window.user.SetCursorPos(self.cursor.x, self.cursor.y)
            (self.output / 'native-input.json').write_text(json.dumps(self.actions, indent=2), encoding='utf-8')
        if not any(error):
            assert self.process.returncode == 0
            log = (self.output / 'process.log').read_text(encoding='utf-8', errors='replace')
            assert 'VUID-' not in log and 'Validation Error' not in log, log[-3000:]


def edit_name(ui, name):
    widgets = ui.until(lambda s: s.get('phase') == 'Editor')['widgets']
    if not any(k.startswith('node.') for k in widgets):
        ui.click('menu.GameObject')
        ui.click('preset.empty')
        widgets = ui.until(lambda s: s.get('nodeCount') == 1)['widgets']
    target = next(k for k in widgets if k.startswith('node.'))
    ui.click(target)
    ui.fill('name', name)
    ui.click('save')
    ui.until(lambda s: s.get('selectedName') == name and not s.get('dirty', True))


def edit_story_opening(executable, project, output, text):
    """Reopen a newly created template. Exercise the visible writer and both history actions."""
    from PIL import Image, ImageChops
    from editor_test_host import EditorHost
    from test_editor_publish_receipt import fill, screenshot
    from graph_input import open_panel as open_graph_panel

    with EditorHost(executable, project / 'project.azureproject', output) as host:
        story = host.edit('story.describe')
        opening = story['document']['start']
        tables = [Path(story['path']).resolve(strict=True)]
        for name in story.get('modules', []):
            assert name.startswith('assets:/'), name
            tables.append((project / 'assets' / name[8:]).resolve(strict=True))
        assert all(p.is_relative_to(project) for p in tables)
        snapshots = {p: p.read_bytes() for p in tables}
        assert len(snapshots) == len(tables)
        path, = [p for p, data in snapshots.items()
                 if any(n['id'] == opening for n in json.loads(data)['value'].get('nodes', []))]
        before = snapshots.pop(path)

        def check_files(expected):
            assert path.read_bytes() == expected, path
            for other, contents in snapshots.items():
                assert other.read_bytes() == contents, ('Unrelated story table was written', other)

        scene_history = host.workspace()['undoCount']
        field = 'story.dialogue'
        open_graph_panel(host, 'story-writing', field)
        for _ in range(6):
            workspace = host.workspace()
            x, y, w, h = workspace['widgets'][field]
            left, top, width, height = workspace['panels']['story-writing']['rect']
            if top + 24 <= y and y + h <= top + height and left < x + w / 2 < left + width:
                break
            # Scroll the inspector column. The middle column owns the graph's zoom wheel.
            host.call('input', event=dict(action='mouse', target='panelrect.story-writing',
                                          offset=[x + w / 2 - left - width / 2, 0], down=False))
            host.frames()
            host.call('input', event=dict(action='wheel', y=-1 if y >= top + 24 else 1))
            host.frames()
        else:
            raise AssertionError(('Dialogue is clipped', x, y, w, h, left, top, width, height))

        def capture(label):
            x, y, w, h = host.workspace()['widgets'][field]
            bounds = tuple(round(v) for v in (x + 4, y + 3, x + w - 5, y + h - 4))
            with Image.open(screenshot(host, 'story-' + label)) as image:
                assert 0 <= bounds[0] < bounds[2] <= image.width and 0 <= bounds[1] < bounds[3] <= image.height
                return image.crop(bounds).convert('RGB')

        original = capture('original')
        fill(host, field, text)
        host.click('menu.File')
        host.click('save')
        changed = path.read_bytes()
        check_files(changed)
        nodes = json.loads(changed)['value']['nodes']
        assert changed != before and next(n['text'] for n in nodes if n['id'] == opening) == text
        # EditorContext only counts scene snapshots here. A story transaction
        # must be reversible in one menu action without adding a scene edit.
        assert host.workspace()['undoCount'] == scene_history
        edited = capture('edited')
        assert ImageChops.difference(original, edited).getbbox(), 'Dialogue pixels did not change'
        for action, expected, pixels in [('Undo', before, original), ('Redo', changed, edited)]:
            host.click('menu.Edit')
            host.click('menu.' + action)
            check_files(expected)
            assert host.workspace()['undoCount'] == scene_history, action
            restored = capture(action.lower())
            assert ImageChops.difference(restored, pixels).getbbox() is None, action + ' left stale text'
        host.click('menu.File')
        host.click('save')
        check_files(changed)
        assert not host.workspace()['dirty']
    return dict(path=path.relative_to(project).as_posix(), node=opening, text=text,
                unchangedTables=[p.relative_to(project).as_posix() for p in snapshots],
                originalSha256=hashlib.sha256(before).hexdigest(), editedSha256=hashlib.sha256(changed).hexdigest(),
                undoRedo=True, fieldRect=[x, y, w, h], panelRect=[left, top, width, height])


def create_from_panel(executable, output, source, project):
    """Switch from a disposable copy to a fresh project without carrying over publish targets."""
    from editor_test_host import EditorHost
    from test_editor_publish_receipt import click_visible, fill, open_panel, screenshot

    opened = output / '原项目'
    old_target = output / '原发布目录'
    shutil.copytree(source, opened)
    with EditorHost(executable, opened / 'project.azureproject', output / 'create') as host:
        open_panel(host)
        fill(host, 'output.path', old_target)
        click_visible(host, 'project.build.replace')
        previous = host.workspace()['build']
        assert previous['replace'] and Path(previous['output']) == old_target
        host.click('menu.File')
        host.click('menu.Projects')
        if 'project.name' not in host.workspace()['widgets']:
            host.click('tab.projects')
        assert {key for key in host.workspace()['widgets'] if key.startswith('project.template.')} == {
            'project.template.empty-3d', 'project.template.empty-2d'}
        host.click('project.template.' + source.name)
        fill(host, 'project.name', project.name)
        fill(host, 'project.create.path', project.parent)
        screenshot(host, 'template-selected')
        host.click('project.create')
        deadline = time.monotonic() + 30
        while Path(host.workspace()['project']['path']) != project / 'project.azureproject':
            assert time.monotonic() < deadline, host.workspace()['feedback']
            host.frames()
        current = open_panel(host)['build']
        assert not current['output'] and not current['replace'] and not current['resultOutput'], current
        assert old_target.is_dir() and not any(old_target.iterdir())
        screenshot(host, 'template-editor')


def create_from_startup(executable, output, source, project):
    with NativeUI(executable, output / 'config', output / 'create', replay=True) as ui:
        ui.click('center.new.tab')
        ui.fill('center.name', project.name)
        ui.fill('center.parent', str(project.parent))
        assert {key for key in ui.state()['widgets'] if key.startswith('center.template.')} == {
            'center.template.empty-3d', 'center.template.empty-2d'}
        ui.click('center.template.' + source.name)
        ui.snapshot('template-selected')
        ui.click('center.create')
        ui.until(lambda s: s.get('phase') == 'Editor' and ui.endpoint_path.is_file())
        endpoint = json.loads(ui.endpoint_path.read_bytes())
        label = 'template-editor'
        for command in (dict(op='screenshot', label=label), dict(op='wait-frames', frames=6)):
            response = exchange(endpoint, ui.token, command)
            assert response['passed'], response
        shutil.copyfile(executable.parent / 'captures' / (label + '.png'), ui.output / (label + '.png'))
        ui.close()


def create_template(install, output, template_id, from_editor=False):
    """Create a project using either UI entry to the installed template catalog."""
    ctypes.WinDLL('user32').SetProcessDPIAware()
    install, output = install.resolve(), output.resolve()
    examples = install / 'share/AzureRender/examples'
    catalog = json.loads((examples / 'project-templates.json').read_bytes())
    assert [entry['id'] for entry in catalog['templates']] == ['empty-3d', 'empty-2d']
    assert template_id in ('empty-3d', 'empty-2d'), template_id
    source = examples / template_id
    template = json.loads((source / 'project.azureproject').read_bytes())
    assert not output.is_relative_to(install)
    parent, name = output / '新建项目', '新建游戏'
    parent.mkdir(parents=True)
    project = parent / name

    def inventory(folder):
        files = [path for path in folder.rglob('*') if path.is_file()]
        return {path.relative_to(folder).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                for path in files}

    original = inventory(source)
    assert not any(p.startswith(('tests/', '.azure/')) for p in original)
    executable = install / 'bin/AzureRender.exe'
    create = create_from_panel if from_editor else create_from_startup
    create(executable, output, source, project)
    selected = json.loads((project / 'project.azureproject').read_bytes())
    assert selected['id'] != template['id'] and selected['name'] == name
    assert selected['startupScene'] == template['startupScene']
    for key in ('runtime', 'scripting', 'gameUi'):
        assert selected.get(key) == template.get(key)
    actual = inventory(project)
    for path, expected in original.items():
        if path != 'project.azureproject' and not path.endswith('.azmeta'):
            assert actual[path] == expected, path
    assert original == inventory(source), 'The installed template was modified'
    report = dict(passed=True, template=template_id, name=name, projectId=selected['id'],
                  project=str(project), startupScene=selected['startupScene'], inputs=original,
                  entry='panel' if from_editor else 'startup', executableSha256=hashlib.sha256(executable.read_bytes()).hexdigest(),
                  physicalInput=False, input='production Dear ImGui replay')
    (output / 'summary.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    print(json.dumps(report, ensure_ascii=False))


EXAMPLES = ('visual-novel', 'after-rain', 'narrative', 'studio-starter')


def open_example(install, output, example, opening_text=None):
    """Open a disposable copy of a standalone example through the installed file picker."""
    from studio_examples import stage_example
    output = output.resolve()
    source = engine_paths.ROOT / 'examples' / example
    executable = install.resolve() / 'bin/AzureRender.exe'
    original = {p: hashlib.sha256(p.read_bytes()).hexdigest() for p in source.rglob('*')
                if p.is_file() and '.azure' not in p.parts}
    project = stage_example(source, output / example)
    with NativeUI(executable, output / 'config', output / 'open', replay=True) as ui:
        ui.click('center.open.tab')
        ui.fill('center.open.path', str(project))
        ui.click('center.open')
        state = ui.until(lambda s: s.get('phase') == 'Editor' and ui.endpoint_path.is_file(), timeout=75)
        assert Path(state['project']['path']) == project and ui.window.find()
        assert ui.window.title() == state['windowTitle'] and state['windowTitle'].endswith(' — Azure Studio')
        ui.snapshot('example-opened')
        ui.close()
    report = dict(passed=True, example=example, project=str(project), title=state['windowTitle'])
    if opening_text:
        report['story'] = edit_story_opening(executable, project.parent, output / 'writer', opening_text)
    for path, digest in original.items():
        assert hashlib.sha256(path.read_bytes()).hexdigest() == digest, path
    (output / 'summary.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    print(json.dumps(report, ensure_ascii=False))


def run(install, output, replay=False):
    ctypes.WinDLL('user32').SetProcessDPIAware()
    install = install.resolve(); output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix='GUI 中文 ', dir=output))
    config = root / '用户配置'
    executable = install / 'bin/AzureRender.exe'
    project = root / 'Monica/project.azureproject'
    with NativeUI(executable, config, output / 'create', replay) as ui:
        ui.snapshot('project-center')
        ui.click('center.new.tab')
        ui.fill('center.name', 'Monica')
        ui.fill('center.parent', str(root))
        ui.snapshot('create-form')
        ui.click('center.create')
        ui.until(lambda s: s.get('phase') == 'Editor')
        ui.window.find();ui.window.resize(1920,1080);time.sleep(.5)
        assert project.is_file()
        edit_name(ui, '初次保存')
        ui.snapshot('saved-editor')
        ui.close()
    metadata = json.loads(project.read_text(encoding='utf-8'))
    published = root / 'GUI 发布 Monica'
    with NativeUI(executable, config, output / 'reopen', replay) as ui:
        ui.click('center.recent.' + metadata['id'])
        ui.until(lambda s: s.get('phase') == 'Editor')
        ui.window.find();ui.window.resize(1920,1080);time.sleep(.5)
        edit_name(ui, 'Monica 主角')
        ui.fill('name', '未保存修改')
        ui.window.close()
        ui.until(lambda s: 'document.cancel' in s.get('widgets', {}))
        ui.click('document.cancel')
        ui.until(lambda s: s.get('dirty') and s.get('documentGuard') == 0)
        ui.click('save')
        ui.until(lambda s: not s.get('dirty', True))
        ui.click('build')
        if 'project.build' not in ui.state().get('widgets', {}): ui.click('tab.build')
        assert Path(ui.state()['build']['install']) == install
        ui.fill('output.path', str(published))
        ui.click('project.build')
        state = ui.until(lambda s: s.get('build', {}).get('passed') is True, timeout=120)
        assert not state['build']['running']
        ui.snapshot('gui-published')
        ui.close()
    moved = root / '移动后的 GUI 发布'
    published.rename(moved)
    # Hide the authoring project to establish that runtime uses only its package.
    project.parent.rename(root / '源项目暂存')
    env = dict(os.environ, PATH=str(Path(os.environ['SystemRoot']) / 'System32'))
    env.pop('AZURERENDER_RESOURCE_ROOT', None)
    result = subprocess.run([str(moved / 'Monica.exe'), '--no-error-dialog', '--smoke-frames', '60',
                             '--runtime-report', str(output / 'game-runtime.json')],
                            cwd=output, env=env, timeout=90)
    assert result.returncode == 0, (moved / 'captures/game-startup.log').read_text(encoding='utf-8', errors='replace')
    runtime = json.loads((output / 'game-runtime.json').read_text(encoding='utf-8'))
    assert runtime.get('steps', 0) > 0 or runtime.get('fixedSteps', 0) > 0
    summary = dict(passed=True, install=str(install), root=str(root), package=str(moved),
                   guiCreate=True, guiReopen=True, guiEditSave=True, unsavedCloseCancel=True,
                   guiPublish=True, movedNativeEntry=True, sourceProjectUnavailable=True,
                   input='production Dear ImGui replay' if replay else 'native Windows messages through GLFW and Dear ImGui', physicalInput='not performed')
    (output / 'summary.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding='utf-8')
    print(json.dumps(summary))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--install', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--replay', action='store_true')
    project = parser.add_mutually_exclusive_group()
    project.add_argument('--create-template', choices=('empty-3d', 'empty-2d'), help='Create an installed blank template')
    project.add_argument('--open-example', choices=EXAMPLES, help='Open a copy of a standalone example')
    parser.add_argument('--opening-text', help='Also test dialogue editing, undo and redo on this new Story project')
    parser.add_argument('--from-editor', action='store_true', help='Use the project browser inside a running editor')
    args = parser.parse_args()
    if args.from_editor and not args.create_template:
        parser.error('Project browser checks require --create-template')
    if args.opening_text and args.open_example != 'visual-novel':
        parser.error('Story editing checks require --open-example visual-novel')
    if args.open_example:
        open_example(args.install, args.output, args.open_example, args.opening_text)
    elif args.create_template:
        create_template(args.install, args.output, args.create_template, args.from_editor)
    else:
        run(args.install, args.output, args.replay)
