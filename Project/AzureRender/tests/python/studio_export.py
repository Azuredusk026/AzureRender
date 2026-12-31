"""Wait for the editor's asynchronous export receipt before closing its window."""
import json
from pathlib import Path
import time

from editor_test_host import EditorHost
from studio_dialog import choose_path
from test_editor_experience import replace_text, type_text


def export_asset(executable, root, filename, output, format_id, *, compression=None, bitrate=None):
    folder = root / format_id
    with EditorHost(executable, root / 'game/project.azureproject', folder) as host:
        original = host.query('document.contentHash')
        metadata = root / 'game/assets' / (filename + '.azmeta')
        asset = json.loads(metadata.read_bytes())['id']
        host.click('assets.search')
        type_text(host, Path(filename).stem)
        host.click('asset.' + asset)
        host.click('assets.import-create')
        host.click('assets.export')
        host.click('export.format')
        host.click('export.format.' + format_id)
        if compression:
            host.click('export.setting.compression')
            host.click('export.setting.compression.' + compression)
        if bitrate:
            replace_text(host, 'export.setting.bitrate', str(bitrate))
        output.mkdir()
        choose_path(host, 'export.browse', output, directory=True)
        host.click('export.plan')
        host.click('export.start')
        deadline = time.monotonic() + 45
        while True:
            data = host.workspace()
            tasks = [task for task in data['tasks'] if task['source'] == 'asset.export']
            assert len(tasks) == 1, tasks
            task = tasks[0]
            if task['state'] != 'running':
                break
            assert time.monotonic() < deadline, task
            host.frames()
        assert task['state'] == 'completed', task
        result = task['result']
        saved = Path(result['output'])
        assert saved.is_file() and saved.stat().st_size > 0 and saved.parent.resolve() == (output / 'exchange').resolve(), result
        assert result['losses'], result
        assert not data['dirty'] and not data['feedback'] and not data['uiErrors'], data['feedback']
        assert host.query('document.contentHash') == original
        (folder / 'receipt.json').write_text(json.dumps(task, ensure_ascii=False, indent=2), encoding='utf-8')
        return result
