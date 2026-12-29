"""Prepare an empty exploration level and its locally imported characters."""
import argparse
import json
from pathlib import Path
import shutil

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

SOURCE=Path(__file__).resolve().parents[3]/'assets_public/exploration'

def prepare_empty(game, *, local=True):
    game=Path(game).resolve()
    if game.exists() and any(game.iterdir()):raise ValueError('Tutorial directory must be empty')
    if local:
        from mannequin.samples import copy_example
        # The empty level still needs each prefab's dependencies and the successor
        # level referenced by the controller. Only replace the startup document.
        source = copy_example("Exploration", game, include_level_metadata=False)
    else:
        source = SOURCE
    assets=game/'assets';assets.mkdir(parents=True,exist_ok=True)
    project=json.loads((source/'project.azureproject').read_text(encoding='utf-8'))
    project['mounts']=[dict(name='assets', path='assets')]
    project['name']='Editor Authored Exploration'
    (game/'project.azureproject').write_text(json.dumps(project,indent=2),encoding='utf-8')
    empty=dict(schemaVersion=1,id='editor-exploration',sceneType='character',resources=[],nodes=[],renderSettings=dict(platform=False))
    (assets/'exploration.azurelevel').write_text(json.dumps(empty),encoding='utf-8')
    if local:
        return game
    for path in (source/'assets').iterdir():
        if path.suffix in ('.lua','.json','.rml','.txt'):shutil.copy2(path,assets/path.name)
    shutil.copytree(source/'assets/prefabs',assets/'prefabs',ignore=shutil.ignore_patterns('*.azmeta'))
    for path in (assets/'prefabs').glob('*.azureprefab'):
        value=json.loads(path.read_text(encoding='utf-8'))
        for resource in value['resources']:
            resource['asset']='engine:/assets_public/exploration/assets/'+resource['asset'].split(':/',1)[1]
        path.write_text(json.dumps(value),encoding='utf-8')
    return game

if __name__=='__main__':
    parser=argparse.ArgumentParser(__doc__);parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    try:
        print(prepare_empty(args.output, local=True))
    except FileNotFoundError as error:
        parser.error(str(error))
