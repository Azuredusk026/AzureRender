"""Exercise property resets and reference picking through real UI input."""
import engine_paths
import argparse
import json
import shutil
import uuid
from pathlib import Path
from editor_test_host import EditorHost
from test_editor_workspace import launch


def numeric_slots(executable, project, output):
    with EditorHost(executable, project / 'project.azureproject', output) as host:
        host.click('node.asset-a')
        before = host.workspace()
        xyz = before['gizmoTranslation']
        target = 'axis.value.azure.transform.translation.1'
        slot = before['widgets'][target]
        host.click(target)
        host.call('input', event=dict(action='text', text='3.125'))
        host.frames()
        for down in (True, False):
            host.call('input', event=dict(action='key', key='Enter', down=down))
            host.frames()
        precise = host.workspace()
        assert precise['gizmoTranslation'] == [xyz[0], 3.125, xyz[2]], precise['gizmoTranslation']
        assert precise['undoCount'] == before['undoCount'] + 1
        # Clicking the letter and clicking the number open the same per-axis menu.
        host.click(target, button='right', offset=[9 - slot[2] / 2, 0])
        popup = host.workspace()['widgets']
        assert 'axis.reset.azure.transform.translation.1' in popup
        host.screenshot('axis-menu')
        host.click('field.reset.azure.transform.translation')
        assert host.workspace()['gizmoTranslation'] == [0, 0, 0]
        assert host.workspace()['undoCount'] == precise['undoCount'] + 1
        host.edit('history.undo')
        host.frames(2)
        assert host.workspace()['gizmoTranslation'] == precise['gizmoTranslation']
        host.edit('history.undo')
        host.frames(2)
        assert host.workspace()['gizmoTranslation'] == xyz
        host.edit('history.redo')
        host.frames(2)
        assert host.workspace()['gizmoTranslation'] == precise['gizmoTranslation']
        host.click('axis.value.azure.transform.scale.2', button='right')
        host.click('field.reset.azure.transform.scale')
        assert host.workspace()['gizmoScale'] == [1, 1, 1]
        assert host.workspace()['uiErrors'] == []


def reveal_node_reference(executable, project, output):
    project_file = project / 'project.azureproject'
    descriptor = json.loads(project_file.read_bytes())
    level = project / 'assets' / descriptor['startupScene'].removeprefix('assets:/')
    scene = json.loads(level.read_bytes())
    owner, group, target = 'reference-owner', 'reference-group', 'reference-target'
    camera = {'type': 'azure.third-person-camera', 'version': 1, 'data': {'target': target}}
    scene['nodes'].extend([
        {'id': owner, 'components': {'azure.third-person-camera': camera}},
        {'id': group},
        {'id': target, 'parentId': group},
    ])
    level.write_text(json.dumps(scene), encoding='utf-8')
    saved = level.read_bytes()
    with EditorHost(executable, project_file, output) as host:
        original = host.query('document.contentHash')
        host.click('outliner.search')
        host.call('input', event={'action': 'text', 'text': owner})
        host.frames()
        host.click('node.' + owner)
        host.click('component.azure.third-person-camera')
        _, _, width, _ = host.workspace()['widgets']['hierarchy.root']
        host.click('hierarchy.root', offset=[8 - width / 2, 0])
        assert 'node.' + owner not in host.workspace()['widgets'], 'Fixture must collapse the scene'
        host.click('menu.View')
        host.click('panel.outliner')
        assert not host.workspace()['panels']['outliner']['open']
        host.click('reference.reveal.azure.third-person-camera.target')
        revealed = host.workspace()
        assert revealed['selection'] == [target]
        assert revealed['panels']['outliner']['open'], 'Node reference must reopen the hierarchy'
        assert 'node.' + target in revealed['widgets'], 'Reference target must appear under its parent'
        host.screenshot('reference-hierarchy-' + output.name)
        host.click('outliner.return-to-search')
        restored = host.workspace()
        visible = {key for key in restored['widgets'] if key.startswith('node.')}
        assert visible == {'node.' + owner}
        assert restored['selection'] == [target]
        assert restored['undoCount'] == 0 and not restored['dirty']
        assert host.query('document.contentHash') == original
    assert level.read_bytes() == saved


def run(executable, root):
    if root.exists():root=root/("run-"+uuid.uuid4().hex[:8])
    root.mkdir(parents=True, exist_ok=True)
    shutil.copytree(engine_paths.ROOT/'assets_public/scene_inspector', root/'game', ignore=shutil.ignore_patterns('.azure'))
    level=root/'game/assets/inspection.azurelevel'
    document=json.loads(level.read_text(encoding='utf-8'))
    document['nodes'][0]['components']['azure.transform']['data']['translation']=[1,2,3]
    document['nodes'][0]['components']['azure.third-person-camera']={'type':'azure.third-person-camera','version':1,'data':{'target':'observer'}}
    level.write_text(json.dumps(document,indent=2)+'\n',encoding='utf-8')
    numeric_slots(executable, root/'game', root/'numeric-slots')
    actions=[dict(frame=25,action='click',target='node.observer'),
             dict(frame=31,action='click',target='axis.value.azure.transform.translation.0',button='right'),
             dict(frame=36,action='click',target='axis.reset.azure.transform.translation.0')]
    data=launch(executable,root,'axis-reset',(1920,1080),1,actions)
    assert data['gizmoTranslation'][0]==0, data['gizmoTranslation']
    assert data['undoCount']==1, data['undoCount']
    assert data['feedback']==[], data['feedback']
    assert 'field.azure.transform.rotation' in data['widgets']
    assert data['gizmoTranslation']==[0,2,3], data['gizmoTranslation']
    pick=[dict(frame=25,action='click',target='node.observer'),
          dict(frame=31,action='click',target='component.azure.third-person-camera'),
          dict(frame=36,action='click',target='reference.pick.azure.third-person-camera.target'),
          dict(frame=42,action='click',target='node.asset-b'),
          dict(frame=47,action='click',target='reference.advanced.azure.third-person-camera.target')]
    reference=launch(executable,root,'reference-pick',(1920,1080),1,pick)
    assert reference['selection']==['observer'], reference['selection']
    assert not reference['referencePicker']
    assert reference['undoCount']==1, reference['undoCount']
    assert reference['feedback']==[], reference['feedback']
    assert 'reference.copy.azure.third-person-camera.target' in reference['widgets']
    saved=json.loads(level.read_text(encoding='utf-8'))
    assert saved['nodes'][0]['components']['azure.third-person-camera']['data']['target']=='asset-b'
    restored=launch(executable,root,'saved-reference',(1920,1080),1,capture=False)
    assert restored['undoCount']==0
    cube=json.loads((root/'game/assets/cube.gltf.azmeta').read_text(encoding='utf-8'))['id']
    located=launch(executable,root,'locate-in-assets',(1920,1080),1,[
        dict(frame=25,action='click',target='node.asset-a'),
        dict(frame=31,action='click',target='tab.console'),
        dict(frame=39,action='click',target='reference.object-asset.'+cube)],capture=False)
    assert located['contentNavigation']['selected']==[cube]
    assert 'asset.'+cube in located['widgets']
    assert located['selection']==['asset-a'] and located['undoCount']==0
    cancel=launch(executable,root,'cancel-pick',(1920,1080),1,pick[:-1]+[
        dict(frame=42,action='key',key='Escape',down=True),dict(frame=43,action='key',key='Escape',down=False)],capture=False)
    assert not cancel['referencePicker'] and cancel['undoCount']==0
    focus=launch(executable,root,'focus-cancel',(1920,1080),1,pick[:-1]+[dict(frame=42,action='focus',focused=False)],capture=False)
    assert not focus['referencePicker'] and focus['undoCount']==0
    multi=launch(executable,root,'mixed-reset',(1920,1080),1,[
        dict(frame=25,action='click',target='node.asset-a'),
        dict(frame=29,action='key',key='A',down=False,ctrl=True),
        dict(frame=31,action='click',target='node.asset-b',ctrl=True),
        dict(frame=34,action='key',key='A',down=False,ctrl=False),
        dict(frame=39,action='click',target='axis.value.azure.transform.translation.0',button='right'),
        dict(frame=44,action='click',target='axis.reset.azure.transform.translation.0')],capture=False)
    assert multi['selection']==['asset-a','asset-b'],multi['selection']
    assert multi['undoCount']==1,multi['undoCount']
    saved=json.loads(level.read_text(encoding='utf-8'))
    transforms={n['id']:n['components']['azure.transform']['data']['translation'] for n in saved['nodes']}
    assert transforms['asset-a']==[0,0,-1] and transforms['asset-b']==[0,0,-1],transforms
    from create_playable_project import create
    second=root/'exploration';second.mkdir();create(second/'game')
    playable=launch(executable,second,'properties',(1920,1080),1,[dict(frame=25,action='click',target='node.hero:body')],capture=False)
    assert 'field.azure.transform.translation' in playable['widgets']
    assert playable['feedback']==[]
    reveal_node_reference(executable, root/'game', root/'locate-node-inspector')
    reveal_node_reference(executable, second/'game', root/'locate-node-exploration')
    summary=dict(passed=True,stage='U9',axisReset=True,preciseClick=True,resetAll=True,referencePick=True,referenceSaveReopen=True,
        nodeReferenceLocatesInBothProjects=True,escapeCancel=True,focusCancel=True,mixedReset=True,
        secondProject=True,input='production Dear ImGui replay',physicalKeyboardMouse='not performed')
    (root/'summary.json').write_text(json.dumps(summary,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(summary))

if __name__=='__main__':
    parser=argparse.ArgumentParser(__doc__)
    parser.add_argument('--executable',required=True,type=Path)
    parser.add_argument('--output',required=True,type=Path)
    args=parser.parse_args()
    run(args.executable.resolve(),args.output.resolve())
