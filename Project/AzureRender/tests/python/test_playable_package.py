"""Publish the full standard quest, hide its inputs, move it and play it."""
import engine_paths
import argparse
import json
import os
from contextlib import contextmanager
from pathlib import Path
import shutil
import subprocess
import tempfile
import build_game
from run_playable_long_run import isolated_environment
from test_level_cycles import prepare, verify
from test_playable_player import run as play


def execute(command,cwd,env=None,timeout=300):
    info=subprocess.STARTUPINFO();info.dwFlags|=subprocess.STARTF_USESHOWWINDOW;info.wShowWindow=0
    result=subprocess.run(list(map(str,command)),cwd=cwd,env=env,capture_output=True,
        encoding='utf-8',errors='replace',timeout=timeout,startupinfo=info)
    assert result.returncode==0,result.stdout+result.stderr
    return result.stdout+result.stderr


def publish(build_dir, editor, output, evidence, root, engine, project):
    install=execute(['cmake','--install',build_dir.resolve(),'--config','Release','--prefix',engine],root)
    (evidence/'install.log').write_text(install,encoding='utf-8')
    task=prepare(project)
    shutil.copy2(task,evidence/'cycles.input.json')
    actions=[dict(frame=1,command='build',install=str(engine),output=str(output),replace=output.exists()),dict(frame=2,command='wait-build')]
    (root/'publish.json').write_text(json.dumps(actions),encoding='utf-8')
    report=evidence/'editor.json'
    log=execute([editor.resolve(),'--editor-close-policy', 'save', '--editor-project',project/'project.azureproject','--editor-actions',root/'publish.json',
        '--fixed-frame-step','--smoke-frames','8','--runtime-report',report],root,
        env=dict(os.environ, AZURERENDER_EDITOR_CONFIG=str(root.resolve() / 'editor-config')))
    (evidence/'editor.log').write_text(log,encoding='utf-8')


def check_publication(output, evidence):
    report = evidence / 'editor.json'
    log = (evidence / 'editor.log').read_text(encoding='utf-8')
    data=json.loads(report.read_text(encoding='utf-8'));assert data['gameBuildPassed'] and all(row['passed'] for row in data['editorActions'])
    assert 'VUID-' not in log and 'Validation Error' not in log and 'Allocator after unload: buffers=0 images=0' in log
    manifest=build_game.verify_package(output)
    assert all('AzureRender.exe' not in item['path'] and 'AzureMetaGen.exe' not in item['path'] for item in manifest['files'])
    assert (output/'GAME-GUIDE.md').is_file() and (output/'QUALITY.json').is_file()
    quality=json.loads((output/'QUALITY.json').read_text(encoding='utf-8'))
    assert quality['entities']==100 and quality['animatedCharacters']==4 and quality['pointLights']==8
    return manifest, quality


@contextmanager
def relocated(output, root):
    moved = root / 'Moved exploration with spaces'
    assert not moved.exists()
    shutil.move(output, moved)
    try:
        yield moved
    finally:
        shutil.move(moved, output)


def play_quest(moved, evidence, env):
    # This starts through the distributed entry before the long input route.
    startup = moved / "captures/game-startup.log"
    assert not startup.exists(), "Published package already has a startup log"
    entry=execute([env['COMSPEC'],'/d','/c','start-game.cmd','--smoke-frames','4','--fixed-frame-step'],moved,env)
    entry += startup.read_text(encoding="utf-8")
    (evidence/'entry.log').write_text(entry,encoding='utf-8')
    assert "Rendered frames: 4" in entry.splitlines()
    assert "VUID-" not in entry and "Validation Error" not in entry
    assert 'Allocator after unload: buffers=0 images=0' in entry
    play(moved/'bin/AzurePlayer.exe',evidence/'quest',project=moved/'game/project.azureproject',env=env,cwd=moved)
    assert json.loads((evidence / 'quest/summary.json').read_text(encoding='utf-8'))['frames'] == 940


def play_cycles(moved, evidence, env, root):
    # Each invocation owns fresh timing files; the Player's overwrite
    # guard remains active while completed reports stay in evidence.
    timing=root/'cycles.json';runtime=root/'cycles.runtime.json'
    log=execute([moved/'bin/AzurePlayer.exe','--project',moved/'game/project.azureproject',
        '--width','1920','--height','1080','--game-actions',evidence/'cycles.input.json',
        '--fixed-frame-step','--smoke-frames','6600','--gpu-timing','--gpu-timing-output',timing,'--runtime-report',runtime],moved,env)
    (evidence/'cycles.log').write_text(log,encoding='utf-8')
    for source in (timing, timing.with_suffix('.csv'), runtime):
        shutil.copy2(source,evidence/source.name)
    assert 'VUID-' not in log and 'Validation Error' not in log and 'Allocator after unload: buffers=0 images=0' in log


def check_cycles(moved, evidence, cycle_root):
    log = (evidence / 'cycles.log').read_text(encoding='utf-8')
    assert 'VUID-' not in log and 'Validation Error' not in log and 'Allocator after unload: buffers=0 images=0' in log
    cycle=verify(evidence / "cycles.json");(evidence/'cycles.summary.json').write_text(json.dumps(cycle,indent=2)+'\n',encoding='utf-8')
    actual=json.loads((evidence / "cycles.json").read_text(encoding='utf-8'));assert Path(actual['asset']).is_relative_to(cycle_root)
    assert actual["samples"] == 6600
    assert actual['sceneWidth']==1920 and actual['sceneHeight']==1080 and actual['sceneTriangles']>0
    game=json.loads((evidence / 'cycles.runtime.json').read_text(encoding='utf-8'));assert not game['scriptErrors'] and not game['presentationErrors']
    build_game.verify_package(moved)
    immutable=moved/'GAME-GUIDE.md';saved=immutable.read_bytes();immutable.write_bytes(saved+b'\nchanged\n')
    try:
        try:build_game.verify_package(moved)
        except ValueError:pass
        else:raise AssertionError('Changed operation guide was accepted')
    finally:immutable.write_bytes(saved)
    return cycle


QUEST_FILES = ('install.log', 'editor.json', 'editor.log', 'entry.log', 'cycles.input.json',
               'quest/runtime.json', 'quest/input.json', 'quest/stdout.log', 'quest/stderr.log', 'quest/summary.json')
CYCLE_FILES = ('cycles.log', 'cycles.json', 'cycles.csv', 'cycles.runtime.json')


def source_digests():
    """Resume only against the modules that actually published and exercised the game."""
    from cli.assets import create_playable_project, create_third_person_project
    from cli.release import game_delivery, game_public_assets
    import project_data
    import run_playable_long_run
    import run_playable_performance
    import test_level_cycles
    import test_playable_player

    sources = (engine_paths, build_game, game_delivery, game_public_assets,
               project_data, create_playable_project, create_third_person_project,
               run_playable_long_run, run_playable_performance, test_level_cycles, test_playable_player)
    paths = [Path(__file__), *(Path(module.__file__) for module in sources)]
    return {file.name: build_game.digest(file) for file in paths}


def checkpoint(stage, identity, evidence, cycle_root=None):
    """Bind each completed process to its exact package, inputs and outputs."""
    files = QUEST_FILES if stage == 'quest' else QUEST_FILES + CYCLE_FILES + ('quest-proof.json',)
    return dict(stage=stage, identity=identity, cycleRoot=cycle_root,
                files={name: build_game.digest(evidence / name) for name in files})


def resume(stage, identity, evidence, digest):
    path = evidence / (stage + '-proof.json')
    assert digest and build_game.digest(path) == digest, 'Unexpected playable checkpoint'
    proof = json.loads(path.read_text(encoding='utf-8'))
    assert proof == checkpoint(stage, identity, evidence, proof['cycleRoot']), 'Playable evidence changed'
    return proof


def record(evidence, proof):
    path = evidence / (proof['stage'] + '-proof.json')
    path.write_text(json.dumps(proof, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(dict(staged=proof['stage'], sha256=build_game.digest(path))), flush=True)


def run(build_dir, editor, output, evidence):
    output = output.resolve()
    evidence = evidence.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    stage = os.environ.get('AZURE_PLAYABLE_STAGE', 'all')
    digest = os.environ.get('AZURE_PLAYABLE_PROOF_SHA256')
    assert stage in ('all', 'quest', 'cycles', 'verify')
    assert bool(digest) == (stage in ('cycles', 'verify'))
    if stage != 'all' and 'CTEST_INTERACTIVE_DEBUG_MODE' in os.environ:
        assert stage == 'verify', 'CTest requires the full workflow or its final verification'
    env = isolated_environment()
    with tempfile.TemporaryDirectory(prefix='playable-input-', dir=evidence) as temporary:
        root = Path(temporary)
        engine = root / 'Release engine'
        project = root / 'Standard exploration'
        if stage in ('all', 'quest'):
            publish(build_dir, editor, output, evidence, root, engine, project)
            project.rename(root / 'Project unavailable')
            engine.rename(root / 'Engine unavailable')
        assert not project.exists() and not engine.exists()
        manifest, quality = check_publication(output, evidence)
        identity = dict(build=str(build_dir.resolve()), editor=str(editor.resolve()), output=str(output),
                        evidence=str(evidence), path=env['PATH'], editorHash=build_game.digest(editor),
                        manifest=build_game.digest(output / 'game_manifest.json'),
                        tools=source_digests())
        if stage in ('cycles', 'verify'):
            previous = resume('quest' if stage == 'cycles' else 'cycles', identity, evidence, digest)
        with relocated(output, root) as moved:
            if stage in ('all', 'quest'):
                play_quest(moved, evidence, env)
            if stage in ('all', 'cycles'):
                play_cycles(moved, evidence, env, root)
            if stage in ('all', 'verify'):
                cycle_root = moved if stage == 'all' else Path(previous['cycleRoot'])
                assert cycle_root.parent.parent == evidence and cycle_root.name == moved.name
                cycle = check_cycles(moved, evidence, cycle_root)
        if stage in ('quest', 'cycles'):
            record(evidence, checkpoint(stage, identity, evidence, str(moved) if stage == 'cycles' else None))
            return
        build_game.verify_package(output)
        summary=dict(status='passed',package=str(output),files=len(manifest['files']),licenses=len(list((output/'share/AzureRender/licenses').glob('*.txt'))),
            movedDirectory=True,sourceUnavailable=True,engineUnavailable=True,isolatedPath=env['PATH'],
            tamperRejected=True,completeQuest=True,quest=json.loads((evidence/'quest/summary.json').read_text()),
            cycles=cycle,quality=quality,packageManifestHash=build_game.digest(output/'game_manifest.json'))
        (evidence/'summary.json').write_text(json.dumps(summary,indent=2)+'\n',encoding='utf-8')
        print(json.dumps(summary),flush=True)
        return summary


if __name__=='__main__':
    parser=argparse.ArgumentParser(__doc__);parser.add_argument('--build-dir',type=Path,required=True)
    parser.add_argument('--editor',type=Path,required=True);parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--evidence',type=Path,required=True);args=parser.parse_args()
    run(args.build_dir,args.editor,args.output,args.evidence)
