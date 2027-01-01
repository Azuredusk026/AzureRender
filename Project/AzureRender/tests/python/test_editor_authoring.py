"""Verify authoring panel discovery and real ImGui controls."""
import engine_paths
import argparse
import json
import shutil
import uuid
from pathlib import Path
from test_editor_workspace import launch
from editor_test_host import EditorHost
from character_test_fixture import copy_courtyard_fixture

def retained_workflows(executable,root):
    with EditorHost(executable,root/'game/project.azureproject',root/'animation-controls') as host:
        original=host.query('document.contentHash')
        host.edit('node.select',id='hero');host.click('focus')
        host.click('menu.View')
        host.click('menu.window.animation')
        host.click('panel.animation')
        host.edit('animation.seek',node='hero',state='walk',time=.25);host.frames()
        def visible_controls(*names):
            widgets=host.workspace()['widgets']
            left,top,width,height=widgets['panelrect.animation']
            for name in names:
                x,y,w,h=widgets['animation.'+name]
                assert w>0 and h>0 and left<=x and x+w<=left+width, (name,x,w,left,width)
                assert top<y and y+h<=top+height, (name,y,h,top,height)
        visible_controls('play-pause','seek','clear','state','fps','reset','step-back','step-forward',
                         'time','speed','crossfade','loop','skeleton')
        host.click('animation.speed',offset=[30,0]);assert host.workspace()['animationTimelines']['hero']['speed']>1
        host.click('animation.loop');assert not host.workspace()['animationTimelines']['hero']['loop']
        host.click('animation.skeleton')
        assert host.workspace()['viewportOverlayPolicies']['skeleton']=='selected'
        host.screenshot('u13-skeleton-preview')
        host.call('input',event=dict(action='mouse',target='panelrect.animation',down=False));host.frames()
        host.call('input',event=dict(action='wheel',y=-4));host.frames()
        visible_controls('morph.0','expression.save','initial-state')
        assert host.query('document.contentHash')==original and not host.workspace()['dirty']
    source=engine_paths.ROOT/'assets_public/scene_inspector'
    shutil.copytree(source,root/'retained-project',ignore=shutil.ignore_patterns('.azure'))
    project=root/'retained-project';scene=project/'assets/inspection.azurelevel'
    shutil.copyfile(scene,project/'assets/second.azurelevel')
    with EditorHost(executable,project/'project.azureproject',root/'retained') as host:
        first=host.workspace()['document']['documentId']
        host.edit('document.open',path='assets:/second.azurelevel');host.frames()
        second=host.workspace()['document']['documentId'];assert first!=second
        host.edit('node.select',id='asset-a');host.edit('node.rename',value='Second scene edit');host.frames()
        host.click('document.tab.inspection.azurelevel');assert host.workspace()['document']['documentId']==first
        host.click('document.tab.second.azurelevel');assert host.workspace()['selectedName']=='Second scene edit'
        def close_tab():
            tab=host.workspace()['widgets']['document.tab.second.azurelevel'];offset=[tab[2]/2-15,0]
            host.call('input',event=dict(action='mouse',target='document.tab.second.azurelevel',offset=offset,down=False));host.frames()
            host.click('document.tab.second.azurelevel',offset=offset)
        close_tab();assert 'document.close.cancel' in host.workspace()['widgets']
        host.click('document.close.cancel');assert len(host.workspace()['documents'])==2
        # Exact component failure location, then real Problems-panel reveal.
        host.edit('component.field',passed=False,type='azure.transform',field='translation',value='invalid')
        problems=host.edit('diagnostic.query',source='component.field')['entries'];problem=problems[-1];assert problem['node']=='asset-a'
        host.edit('document.activate', id=first)
        host.frames()
        host.click('menu.View')
        host.click('menu.window.analysis')
        host.click('panel.problems')
        visible = host.workspace()
        panel = visible['panels']['problems']['rect']
        row = visible['widgets']['problem.' + problem['id']]
        assert panel[1] < row[1] and row[1] + row[3] <= panel[1] + panel[3], (panel, row)
        assert 'problem.copy.' + problem['id'] + '.node' not in visible['widgets']
        host.click('problem.' + problem['id'])
        assert host.workspace()['document']['documentId']==second and host.workspace()['selection']==['asset-a']
        host.screenshot('u13-problem-location')
        close_tab();host.click('document.close.save')
        assert len(host.workspace()['documents'])==1
        assert next(n for n in json.loads((project/'assets/second.azurelevel').read_text())['nodes'] if n['id']=='asset-a')['name']=='Second scene edit'
    source=engine_paths.ROOT/'assets_public/physics_door'
    shutil.copytree(source,root/'prefab-project',ignore=shutil.ignore_patterns('.azure'))
    project=root/'prefab-project'
    with EditorHost(executable,project/'project.azureproject',root/'prefab') as host:
        host.edit('selection.click',id='fixed');host.edit('selection.click',id='moving',ctrl=True);host.edit('selection.click',id='joint',ctrl=True)
        host.click('tool.prefabs');host.click('prefab.create')
        assert (project/'assets/NewPrefab.azureprefab').is_file()
        host.edit('prefab.place',asset='assets:/NewPrefab.azureprefab',instance='door-copy');host.edit('node.select',id='door-copy:moving')
        host.edit('node.rename',value='Reusable door');host.frames()
        host.edit('prefab.place',asset='assets:/NewPrefab.azureprefab',instance='door-other')
        host.edit('node.select',id='door-other:moving')
        host.edit('node.rename',value='Other door')
        host.edit('node.select',id='door-copy:moving');host.frames()
        host.click('prefab.instance');host.click('prefab.instance.door-other')
        host.click('prefab.field.moving/name');host.click('prefab.revert')
        other_fields=host.edit('prefab.overrides',instance='door-other')['fields']
        assert not any(field['node']=='moving' and field['path']=='/name' for field in other_fields), (
            'The manual instance choice must stay active while the scene selects another instance')
        assert host.workspace()['selectedName']=='Reusable door'
        host.click('prefab.instance');host.click('prefab.instance.door-copy')
        host.click('prefab.field.moving/name');host.click('prefab.revert');assert host.workspace()['selectedName']=='moving'
        host.edit('history.undo');host.frames();host.click('prefab.field.moving/name');host.click('prefab.apply')
        assert next(n for n in json.loads((project/'assets/NewPrefab.azureprefab').read_text())['nodes'] if n['id']=='moving')['name']=='Reusable door'
        host.screenshot('u13-prefab-source')
        # Source history controls sit below the fold in the bottom dock.
        host.call('input',event=dict(action='mouse',target='panelrect.prefabs',down=False));host.frames()
        host.call('input',event=dict(action='wheel',y=-4));host.frames()
        host.click('prefab.undo-apply');assert next(n for n in json.loads((project/'assets/NewPrefab.azureprefab').read_text())['nodes'] if n['id']=='moving')['name']=='moving'
        host.click('prefab.redo-apply');assert next(n for n in json.loads((project/'assets/NewPrefab.azureprefab').read_text())['nodes'] if n['id']=='moving')['name']=='Reusable door'

def run(executable, output):
    root=output/('run-'+uuid.uuid4().hex[:8]);root.mkdir(parents=True)
    copy_courtyard_fixture(root/'game')
    actions=[dict(frame=20,action='click',target='tool.assistance')]
    data=launch(executable,root,'assistance',(1920,1080),1,actions,capture=True)
    assert data['panels']['assistance']['open']
    assert 'assistance.unavailable' in data['widgets'], 'Optional model service leaves an explicit manual authoring explanation'
    with EditorHost(executable,root/'game/project.azureproject',root/'scripts') as host:
        host.click('tool.scripts')
        host.click('script.create')
        scripts=host.workspace()
        assert scripts['panels']['scripts']['open']
        assert (root/'game/assets/NewBehaviour.lua').is_file()
        assert not scripts['dirty'] and scripts['undoCount']==0
        assert 'script.reload' in scripts['widgets'], 'Creating a script must retain the authoring panel'
        assert 'script.locate-created' in scripts['widgets'], 'The creation receipt must provide a locator'
        panel_x,panel_y,panel_width,panel_height=scripts['widgets']['panelrect.scripts']
        for control in ('script.reload','script.locate-created','script.template-path-label','script.template-path'):
            x,y,width,height=scripts['widgets'][control]
            assert panel_x<=x and x+width<=panel_x+panel_width, (control,scripts['widgets'][control])
            assert panel_y<=y and y+height<=panel_y+panel_height, (control,scripts['widgets'][control])
        host.screenshot('u13-script-created')
        host.click('script.reload')
        assert 'script.locate-created' in host.workspace()['widgets']
        asset=next(row['id'] for row in host.edit('assets.catalog',type='script')
                   if row['path']=='assets:/NewBehaviour.lua')
        host.click('script.locate-created')
        located=host.workspace()
        assert located['contentNavigation']['selected']==[asset]
        assert 'asset.'+asset in located['widgets']
        host.click('tab.scripts')
        assert 'script.locate-created' in host.workspace()['widgets']
    actions=[dict(frame=20,action='click',target='tool.animation'),dict(frame=24,action='click',target='node.hero'),dict(frame=28,action='click',target='animation.play-pause'),dict(frame=33,action='click',target='node.guide'),dict(frame=38,action='click',target='animation.play-pause')]
    animation=launch(executable,root,'animation',(1920,1080),1,actions,capture=True)
    tracks=animation['animationTimelines']
    assert tracks['hero']['playing'] and tracks['guide']['playing']
    assert tracks['hero']['time']>tracks['guide']['time']>0
    assert not animation['dirty'] and animation['undoCount']==0
    retained_workflows(executable,root)
    (root/'summary.json').write_text(json.dumps(dict(assistance=True,scripts=True,animation=tracks),indent=2)+'\n',encoding='utf-8')

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();run(args.executable.resolve(),args.output.resolve())
