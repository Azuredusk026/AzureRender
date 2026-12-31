"""Drive an editor-owned Windows file or directory dialog, without global keyboard input."""
from pathlib import Path

from test_local_media_player import native_selection


def choose_path(host, target, value, *, directory=False):
    requested = None if value is None else Path(value).resolve()
    if requested is not None:
        assert (requested.is_dir() if directory else requested.is_file()), requested
    native_selection(host.process.pid, target, [requested] if requested else None,
                     lambda: host.click(target), directory=directory)
    if hasattr(host, 'evidence'):
        host.evidence.append(dict(op='native-path', widget=target, directory=directory,
                                  selected=str(requested) if requested else None))
        host.frames()


def choose_field(host, target, value):
    fields = {
        'center.open.path': ('center.open.browse', False),
        'center.parent': ('center.parent.browse', True),
        'project.open.path': ('project.open.browse', False),
        'project.create.path': ('project.create.browse', True),
        'install.path': ('install.browse', True),
        'output.path': ('output.browse', True),
        'export.path': ('export.browse', True),
        'import.path': ('import.browse', False),
    }
    if target not in fields:
        return False
    button, directory = fields[target]
    path = Path(value).resolve()
    if directory and target != 'install.path':
        path.mkdir(parents=True, exist_ok=True)
    choose_path(host, button, path, directory=directory)
    return True


def replay_with_dialogs(command, folder, env, startup, dialogs):
    """Wait for real picker windows started by the recorded ImGui clicks."""
    import subprocess
    with (folder / 'stdout.log').open('wb') as out, (folder / 'stderr.log').open('wb') as err:
        process = subprocess.Popen(command, cwd=folder, env=env, stdout=out, stderr=err, startupinfo=startup)
        try:
            for item in dialogs:
                path = Path(item['path']).resolve()
                directory = item.get('directory', False)
                if directory:
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    assert path.is_file(), path
                native_selection(process.pid, item['target'], [path], lambda: None, directory=directory)
            process.wait(timeout=180)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)
    return subprocess.CompletedProcess(command, process.returncode,
        (folder / 'stdout.log').read_text(encoding='utf-8', errors='replace'),
        (folder / 'stderr.log').read_text(encoding='utf-8', errors='replace'))
