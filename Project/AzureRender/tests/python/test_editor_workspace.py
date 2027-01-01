"""Exercise real Dear ImGui hit testing, text focus, docking and DPI."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile
from create_playable_project import create
from editor_gpu_groups import select
from editor_test_host import panel_menu


def launch(executable, root, name, size, dpi, actions=(), capture=True, config=None, close_policy="save"):
    folder=root/name;folder.mkdir(parents=True)
    config=config or folder/'config'
    project=root/'game/project.azureproject'
    opened={'viewport','outliner','inspector','assets','console'}
    expanded, dialogs = [], []
    shift = 0
    for action in sorted(actions, key=lambda a: a['frame']):
        if action['action'] == 'choose':
            dialogs.append(action)
            action = dict(frame=action['frame'], action='click', target=action['target'])
        target = action.get('target', '')
        route = [target]
        if action['action'] == 'click':
            if target.startswith('tool.') and target[5:] not in opened:
                route = panel_menu(target[5:])
                opened.add(target[5:])
            elif target.startswith('panel.'):
                route = panel_menu(target[6:])
            elif target in ('save', 'build'):
                route = ['menu.File', target]
            elif target == 'simulate':
                route = ['play.options', target]
            elif target.startswith('layout.') or target == 'menu.Reset Layout':
                route = ['menu.View', 'menu.window.layout', target]
        if len(route) == 3 and route[1] == 'menu.window.render':
            if route[-1] in ('panel.gameplay-debug', 'panel.capture', 'panel.problems', 'panel.ui-catalog'):
                route[1] = 'menu.window.analysis'
            elif route[-1] == 'panel.animation':
                route[1] = 'menu.window.animation'
        if len(route) > 1 and expanded and expanded[-1].get('target') == route[0]:
            route = route[1:]
        frame = action['frame'] + shift
        if len(route) > 1:
            first = max(expanded[-1]['frame'] + 3 if expanded else 3, frame - 4 * (len(route) - 1))
            shift += first + 4 * (len(route) - 1) - frame
            for index, widget in enumerate(route[:-1]):
                expanded.append(dict(frame=first + 4 * index, action='click', target=widget))
        expanded.append(dict(action, frame=action['frame'] + shift, **({'target': route[-1]} if target else {})))
    actions = expanded
    task=folder/'ui-input.json';task.write_text(json.dumps(actions,ensure_ascii=False),encoding='utf-8')
    env=os.environ.copy();env['AZURERENDER_EDITOR_CONFIG']=str(config)
    env['AZURERENDER_EDITOR_UI_ACTIONS']=str(task);env['AZURERENDER_EDITOR_DPI']=str(dpi)
    report=folder/'runtime.json'
    count=max([16]+[a['frame']+8 for a in actions])
    command=[str(executable),'--editor-close-policy', close_policy, '--editor-project',str(project),'--width',str(size[0]),'--height',str(size[1]),
             '--runtime-report',str(report),'--fixed-frame-step']
    command += ['--capture-dir',str(folder/'capture'),'--capture-frames',str(count)] if capture else ['--smoke-frames',str(count)]
    info=subprocess.STARTUPINFO();info.dwFlags|=subprocess.STARTF_USESHOWWINDOW;info.wShowWindow=0
    if dialogs:
        from studio_dialog import replay_with_dialogs
        (folder/'dialogs.json').write_text(json.dumps(dialogs, ensure_ascii=False), encoding='utf-8')
        result = replay_with_dialogs(command, folder, env, info, dialogs)
    else:
        result=subprocess.run(command,cwd=folder,env=env,capture_output=True,encoding='utf-8',errors='replace',timeout=180,startupinfo=info)
    (folder/'stdout.log').write_bytes(result.stdout.encode());(folder/'stderr.log').write_bytes(result.stderr.encode())
    assert result.returncode==0,f'Exit code: {result.returncode}\n'+result.stdout+result.stderr
    assert 'VUID-' not in result.stderr and 'Validation Error' not in result.stderr
    assert '[imgui-error]' not in result.stdout + result.stderr, result.stdout + result.stderr
    assert 'Allocator after unload: buffers=0 images=0' in result.stdout
    data=json.loads(report.read_text(encoding='utf-8'))['editorWorkspace']
    required={'viewport','outliner','inspector','assets','capture','console','build','animation',
              'gameplay-debug','settings','projects','environment','render-graph','workbench-presets'}
    assert 'story-writing' not in data['panels'] and data['plugins'] == [], 'Unexpected project plugin'
    extensions={'scripts','problems','assistance','prefabs','ui-catalog','package-manager'}
    assert 'npr-study' not in data['panels'] and not any(k.startswith('npr.') for k in data['widgets'])
    panels=set(data['panels'])
    assert data['version']==4, data['version']
    assert required <= panels, ('missing panels', required - panels)
    assert panels <= required | extensions, ('unknown panels', panels - required - extensions)
    assert data['image']['width']>=480 and data['image']['height']>=270,data['image']
    assert all('open' in panel for panel in data['panels'].values())
    assert data['uiErrors']==[],data['uiErrors']
    return data


def check_dpi(executable, root, cases):
    results={}
    hitErrors=[]
    for dpi,size in cases:
        name=f'{size[0]}x{size[1]}-{dpi}'
        results[name]=launch(executable,root,name,size,dpi)
        assert all(p['docked'] for key,p in results[name]['panels'].items() if p['open'])
        browser=results[name]['panels']['assets']['rect']
        first=results[name]['visibleAssets'][0]['id']
        row=results[name]['widgets']['asset.'+first]
        assert browser[1]<=row[1] and row[1]+row[3]<=browser[1]+browser[3], (name,'No fully visible asset row',row,browser)
        # Independent pinhole calculation for the initial focused hero.
        imageRect=results[name]['image']
        position=results[name]['camera']['position'];target=results[name]['camera']['target']
        def normalize(vector):
            length=math.sqrt(sum(value*value for value in vector));return [value/length for value in vector]
        forward=normalize([b-a for a,b in zip(position,target)])
        right=normalize([-forward[2],0,forward[0]])
        up=[right[1]*forward[2]-right[2]*forward[1],right[2]*forward[0]-right[0]*forward[2],right[0]*forward[1]-right[1]*forward[0]]
        relative=[-value for value in position]
        depth=sum(a*b for a,b in zip(relative,forward))
        tangent=math.tan(math.pi/6)/1.6
        expected=(imageRect['x']+imageRect['width']*(1+sum(a*b for a,b in zip(relative,right))/(depth*tangent*imageRect['width']/imageRect['height']))/2,
                  imageRect['y']+imageRect['height']*(1-sum(a*b for a,b in zip(relative,up))/(depth*tangent))/2)
        rect=results[name]['widgets']['gizmo.center']
        error=math.hypot(rect[0]+rect[2]/2-expected[0],rect[1]+rect[3]/2-expected[1])
        assert error<=2,(name,error)
        from PIL import Image
        pixels=Image.open(root/name/'capture/frame_000015.png').convert('RGB')
        # Independently project the mature handle endpoint using its public screen size.
        # Projection, raster and input targets retain the two physical pixel budget.
        factor = 100 * dpi * depth * tangent / imageRect['height']
        yrelative = [-position[0], factor-position[1], -position[2]]
        ydepth = sum(a*b for a,b in zip(yrelative,forward))
        green = (imageRect['x']+imageRect['width']*(1+sum(a*b for a,b in zip(yrelative,right))/(ydepth*tangent*imageRect['width']/imageRect['height']))/2,
                 imageRect['y']+imageRect['height']*(1-sum(a*b for a,b in zip(yrelative,up))/(ydepth*tangent))/2)
        handle=results[name]['widgets']['gizmo.1']
        handleError=math.hypot(handle[0]+handle[2]/2-green[0],handle[1]+handle[3]/2-green[1])
        assert handleError<=2,(name,handleError)
        matches=[]
        for y in range(round(green[1])-2,round(green[1])+3):
            for x in range(round(green[0])-2,round(green[0])+3):
                if max(abs(a-b) for a,b in zip(pixels.getpixel((x,y)),(80,220,110)))<=5:matches.append((x,y))
        assert matches,(name,'Rendered Y handle missing at the projected mouse target')
        rasterError=min(math.hypot(x-green[0],y-green[1]) for x,y in matches)
        assert rasterError<=2,(name,rasterError)
        hitErrors.append(dict(case=name,projectionErrorPixels=error,handleProjectionErrorPixels=handleError,rasterErrorPixels=rasterError))
        if dpi==1 and size[0]==1920:
            from PIL import Image
            rect=results[name]['panels']['outliner']['rect']
            color=Image.open(root/name/'capture/frame_000015.png').convert('RGB').getpixel((round(rect[0]+12),round(rect[1]+rect[3]-20)))
            assert max(abs(a-b) for a,b in zip(color,(36,38,43)))<=2,color
    return hitErrors


def check_controls(executable, root):
    actions=[]
    def click(frame,target):actions.append(dict(frame=frame,action='click',target=target))
    def key(frame,key,down=True,ctrl=False):actions.append(dict(frame=frame,action='key',key=key,down=down,ctrl=ctrl))
    click(25,'node.hero:body');click(30,'name');key(33,'A',ctrl=True);key(34,'A',False,True);key(35,'A',False,False)
    actions.append(dict(frame=36,action='text',text='中文主角'))
    key(39,'Enter');key(40,'Enter',False);click(45,'save')
    click(50,'play');click(55,'pause');click(60,'step');click(65,'resume');click(70,'stop')
    click(75,'menu.View');click(79,'panel.console')
    data=launch(executable,root,'controls',(1920,1080),1,actions,capture=False)
    assert data['selectedName']=='中文主角',data
    states={r['frame']:r for r in data['history']}
    clicks = {a['target']: a['frame'] for a in json.loads((root/'controls/ui-input.json').read_text(encoding='utf-8'))
              if a['action'] == 'click'}
    after = {key: states[clicks[key]+2] for key in ('play', 'pause', 'resume', 'stop')}
    assert after['play']['playing'] and after['pause']['paused']
    assert after['resume']['playing'] and not after['resume']['paused'] and not after['stop']['playing']
    assert not data['panels']['console']['open']
    config=root/'controls/config'
    restored=launch(executable,root,'reopened',(1920,1080),1,capture=False,config=config)
    assert not restored['panels']['console']['open'] and restored['selectedName']=='中文主角'
    (config/'workspace.json').write_text('{broken',encoding='utf-8')
    recovered=launch(executable,root,'corrupt',(1920,1080),1,config=config)
    assert recovered['panels']['console']['open'] and recovered['diagnostic']
    iniConfig=root/'reopened/config-copy';iniConfig.mkdir()
    import shutil
    for filename in ('workspace.json','layout.ini'):shutil.copy2(root/'reopened/config'/filename if (root/'reopened/config'/filename).exists() else config/filename,iniConfig/filename)
    # Save a valid configuration first, then corrupt only its docking bytes.
    launch(executable,root,'ini-valid',(1920,1080),1,capture=False,config=iniConfig)
    with (iniConfig/'layout.ini').open('a',encoding='utf-8') as file:file.write('\n[Docking][Data]\nmalformed\n')
    iniRecovered=launch(executable,root,'ini-corrupt',(1920,1080),1,capture=False,config=iniConfig)
    assert iniRecovered['diagnostic'] and all(p['docked'] for key,p in iniRecovered['panels'].items() if p['open'])
    return len(actions)


def check_focus(executable, root):
    focus=[dict(frame=25,action='click',target='name')]
    for index,(value,ctrl) in enumerate((('W',False),('A',False),('S',False),('D',False),('Shift',False),('D',True),('Z',True),('Y',True),('S',True),('Delete',False))):
        frame=28+index*3
        focus.extend([dict(frame=frame,action='key',key=value,down=True,ctrl=ctrl),dict(frame=frame+1,action='key',key=value,down=False,ctrl=False)])
    savedLevels={str(path):path.read_bytes() for path in (root/'game').rglob('*.azurelevel')}
    focused=launch(executable,root,'text-focus',(1920,1080),1,focus,capture=False)
    assert all(Path(path).read_bytes()==value for path,value in savedLevels.items()),'Text focus Ctrl+S must not save scene'
    states=focused['history'];assert all(state['nodeCount']==states[0]['nodeCount'] and state['translation']==states[0]['translation'] and not state['playing'] for state in states)
    dynamic=launch(executable,root,'dynamic-dpi',(1280,720),1,[dict(frame=25,action='dpi',scale=2),dict(frame=35,action='dpi',scale=1.5)])
    assert dynamic['dpi']==1.5 and all(p['docked'] for key,p in dynamic['panels'].items() if p['open'])


def check_compact_restore(executable, root):
    # Keep an ordinary authoring layout, including its bottom asset dock.
    wide = launch(executable, root, 'wide-layout', (1920, 1080), 1.25, [
        dict(frame=10, action='click', target='menu.View'),
        dict(frame=15, action='click', target='panel.environment'),
    ], capture=False)
    compact = launch(executable, root, 'compact-restore', (1280, 720), 1.5,
                     [dict(frame=12, action='click', target='environment.library')],
                     config=root/'wide-layout/config', capture=False)
    for name in ('assets', 'console', 'environment', 'viewport', 'outliner', 'inspector'):
        assert wide['panels'][name]['open'], name
        panel = compact['panels'][name]
        assert panel['open'] and panel['docked'], (name, panel)
    bottom = compact['panels']['assets']['rect']
    view = compact['image']
    assert bottom[1] >= view['y'] + view['height'] - 1 and bottom[3] >= 85 * compact['dpi']
    assert 'environment.asset.pine_attic' in compact['widgets']
    assert not compact['dirty']


def check_reset(executable, root):
    config = root / 'controls/config'
    reset=launch(executable,root,'reset',(1920,1080),1,[dict(frame=25,action='click',target='menu.View'),dict(frame=29,action='click',target='menu.Reset Layout')],capture=False,config=config)
    assert all(reset['panels'][key]['open'] and reset['panels'][key]['docked'] for key in {'viewport','outliner','inspector','assets','console'})
    hidden={'scripts','problems','assistance','prefabs','capture','build','animation','gameplay-debug',
            'render-graph','workbench-presets'}
    assert all(not reset['panels'][key]['open'] for key in hidden & set(reset['panels']))


def check_manipulation(executable, root):
    for mode,field,baseline in (('Move','gizmoTranslation',0),('Rotate','gizmoRotation',0),('Scale','gizmoScale',1)):
        events=[dict(frame=25,action='click',target='node.hero:body'),dict(frame=28,action='click',target='focus'),dict(frame=30,action='click',target='mode.'+mode),
            dict(frame=35,action='mouse',target='gizmo.0',down=True),dict(frame=38,action='mouse',target='gizmo.0',down=True,offset=[30,0]),dict(frame=41,action='mouse',target='gizmo.0',down=False,offset=[30,0])]
        manipulated=launch(executable,root,'gizmo-'+mode,(1920,1080),1,events,capture=False)
        assert manipulated[field][0]>baseline,manipulated[field]


def check_assets(executable, root):
    scripts=launch(executable,root,'asset-scripts',(1920,1080),1,[dict(frame=25,action='click',target='tool.assets'),dict(frame=29,action='click',target='assets.type'),dict(frame=33,action='click',target='type.Scripts')])
    assert scripts['visibleAssets'] and all(asset['type']=='script' for asset in scripts['visibleAssets'])
    picking=launch(executable,root,'picking',(1920,1080),1,[dict(frame=25,action='click',target='node.hero:body'),dict(frame=28,action='click',target='focus'),dict(frame=32,action='click',target='node.ground'),dict(frame=36,action='click',target='pick.hero:body')],capture=False)
    assert picking['history'][-1]['selected']=='hero:body',picking['history'][-1]


def check_docking(executable, root):
    drag=launch(executable,root,'dock-drag',(1920,1080),1,[dict(frame=23,action='mouse',target='tab.assets',down=False),dict(frame=25,action='mouse',target='tab.assets',down=True),dict(frame=29,action='mouse',target='panelrect.outliner',down=True),dict(frame=33,action='mouse',target='panelrect.outliner',down=True),dict(frame=37,action='mouse',target='panelrect.outliner',down=False)],capture=False)
    assert drag['panels']['assets']['docked'] and drag['panels']['assets']['rect'][1]<500,drag['panels']['assets']
    dragReload=launch(executable,root,'dock-reopened',(1920,1080),1,capture=False,config=root/'dock-drag/config')
    assert dragReload['panels']['assets']['rect']==drag['panels']['assets']['rect']


def main(executable, root):
    root.mkdir(parents=True, exist_ok=True)
    create(root / 'game')
    cases = [(dpi, size) for dpi in (1, 1.25, 1.5, 2) for size in ((1920, 1080), (1280, 720))]
    cases += [(.75, (1280, 720)), (3, (3840, 2160))]
    names = list(dict.fromkeys(f'dpi-{dpi}' for dpi, _ in cases))
    groups = select('AzureEditor.WorkspaceGpu', executable,
                    names + ['controls', 'focus', 'manipulation', 'assets', 'dock'])
    errors = check_dpi(executable, root, [(dpi, size) for dpi, size in cases if f'dpi-{dpi}' in groups])
    summary = dict(groups=groups, dpiCases=len(errors), hitErrors=errors)
    if 'controls' in groups:
        count = check_controls(executable, root)
        summary.update(realImGuiEvents=count, chineseSaveReload=True, runControls=True,
                       panelPersistence=True, corruptionRecovery=True, iniIntegrity=True)
    if 'focus' in groups:
        check_focus(executable, root)
        check_compact_restore(executable, root)
        summary.update(textFocusProtection=True, dynamicDpi=True, compactRestore=True)
    if 'controls' in groups:
        # Corruption recovery, reopening and layout reset share the same preferences.
        check_reset(executable, root)
        summary.update(layoutReset=True)
    if 'manipulation' in groups:
        check_manipulation(executable, root)
        summary.update(gizmoModes=3)
    if 'assets' in groups:
        check_assets(executable, root)
        summary.update(scriptAssets=True, viewportPicking=True)
    if 'dock' in groups:
        check_docking(executable, root)
        summary.update(dockDragPersistence=True)
    summary.update(passed=True)
    (root/'summary.json').write_bytes((json.dumps(summary,indent=2)+'\n').encode());print(json.dumps(summary))


if __name__=='__main__':
    parser=argparse.ArgumentParser(__doc__);parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='azure_workspace_') as temporary:
        main(args.executable.resolve(),args.output.resolve() if args.output else Path(temporary))
