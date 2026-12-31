"""Check GUI recovery for missing, incompatible and relocated project documents."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
from test_gui_delivery_flow import NativeUI


def run(install, output, executable=None):
    executable = (executable or install / 'bin/AzureRender.exe').resolve()
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix='Recovery 中文 ', dir=output))
    original = root / '原位置'
    env = dict(os.environ, PATH=str(Path(os.environ['SystemRoot']) / 'System32'))
    env.pop('AZURERENDER_RESOURCE_ROOT', None)
    result = subprocess.run([str(executable.parent / 'AzurePlayer.exe'), '--create-game', str(original)],
                            env=env, cwd=root, capture_output=True, timeout=60)
    assert result.returncode == 0, result.stderr
    document = json.loads((original / 'project.azureproject').read_text(encoding='utf-8'))
    moved = root / '移动后的位置'
    original.rename(moved)
    incompatible = moved / 'incompatible.azureproject'
    incompatible.write_text(json.dumps(dict(document, engine=dict(id='AzureRender', projectApiVersion=99))), encoding='utf-8')
    config = root / '中文用户配置'; config.mkdir()
    history = config / 'recent-projects.json'
    history.write_text(json.dumps(dict(schemaVersion=1, projects=[
        dict(id=document['id'], name=document['name'], path=str(original / 'project.azureproject')),
        dict(id='missing', name='失效记录', path=str(root / 'missing.azureproject')),
        dict(id='incompatible', name='版本不兼容', path=str(incompatible))]), ensure_ascii=False), encoding='utf-8')
    with NativeUI(executable, config, output / 'recover', replay=True) as ui:
        state = ui.until(lambda s: len(s.get('recent', [])) == 3)
        assert ui.window.find() and ui.window.title() == 'Azure Studio'
        assert all(not p['available'] for p in state['recent'])
        for item in state['recent']:
            assert item['diagnostic'] and item['path'] not in item['diagnostic']
            assert 'Cannot open project:' not in item['diagnostic']
        assert 'center.clear-unavailable' in state['widgets']
        ui.snapshot('invalid-recents')
        ui.click('center.refresh')
        refreshed = ui.state()
        assert 'center.notice' in refreshed['widgets'] and refreshed['recent'] == state['recent']
        ui.click('center.open.tab')
        # The Windows picker only accepts existing files. Simulate a subsequent move.
        missing = root / 'missing.azureproject'
        missing.write_text('{}', encoding='utf-8')
        ui.fill('center.open.path', str(missing))
        missing.unlink()
        ui.click('center.open')
        failed = ui.until(lambda s: s.get('diagnostic') and not s.get('busy'))
        assert '找不到项目文档' in failed['diagnostic'] and str(root) not in failed['diagnostic'], failed['diagnostic']
        ui.snapshot('missing-project')
        ui.fill('center.open.path', str(incompatible))
        ui.click('center.open')
        ui.until(lambda s: '项目版本不兼容' in s.get('diagnostic', '') and not s.get('busy'))
        ui.snapshot('incompatible-project')
        ui.click('center.recent.tab')
        from studio_dialog import choose_path
        choose_path(ui, 'center.locate.' + document['id'], moved / 'project.azureproject')
        ui.until(lambda s: s.get('phase') == 'Editor')
        assert ui.state()['project']['id'] == document['id']
        ui.close()
    records = json.loads(history.read_text(encoding='utf-8'))['projects']
    assert sum(r['id'] == document['id'] for r in records) == 1
    assert records[0]['path'] == str(moved / 'project.azureproject')
    with NativeUI(executable, config, output / 'restored', replay=True) as ui:
        state = ui.until(lambda s: len(s.get('recent', [])) == 3)
        assert state['recent'][0]['available']
        assert not state['recent'][1]['available'] and not state['recent'][2]['available']
        ui.snapshot('relocated-recent')
        ui.click('center.clear-unavailable')
        after = ui.until(lambda s: len(s.get('recent', [])) == 1 and 'center.notice' in s['widgets'])
        assert after['recent'][0]['id'] == document['id']
        ui.snapshot('cleaned-history')
        ui.close()
    assert json.loads(history.read_bytes())['projects'] == records[:1]
    assert incompatible.is_file() and (moved / 'project.azureproject').is_file()
    with NativeUI(executable, config, output / 'restart', replay=True) as ui:
        state = ui.until(lambda s: len(s.get('recent', [])) == 1)
        assert state['recent'][0]['available'] and state['recent'][0]['id'] == document['id']
        ui.click('center.new.tab')
        assert {key for key in ui.state()['widgets'] if key.startswith('center.template.')} == {
            'center.template.empty-2d', 'center.template.empty-3d'}
        ui.snapshot('blank-templates')
        ui.close()
    summary = dict(passed=True, missingProjectRecovery=True, incompatibleApiRecovery=True,
                   movedProjectOpened=True, relocatedHistoryDeduplicated=True, invalidRecentVisible=True,
                   chineseUserConfiguration=True, clearUnavailable=True, restart=True, nativeTitle='Azure Studio', input='production Dear ImGui replay', physicalInput='not performed')
    (output / 'summary.json').write_text(json.dumps(summary, indent=2), encoding='utf-8')
    print(json.dumps(summary))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    program = parser.add_mutually_exclusive_group(required=True)
    program.add_argument('--install', type=Path)
    program.add_argument('--executable', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    run(args.install, args.output, args.executable)
