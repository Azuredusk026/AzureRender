"""Validate native messages and relative SendInput through GLFW capture.

Both native input entry points share this window driver. Captured mouse
movement uses relative input because GLFW hides and recenters the cursor.
"""
import engine_paths
import argparse
import ctypes
from ctypes import wintypes
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
from pathlib import Path
import secrets
import shutil
import struct
import subprocess
import time
from create_playable_project import create
from character_test_fixture import copy_asset_fixture
from editor_test_host import EditorWindow
from validation_endpoint import exchange
from validation_endpoint import wait_for_endpoint


def owns_window(window):
    owner = wintypes.DWORD()
    return (window.user.GetWindowThreadProcessId(window.handle, ctypes.byref(owner))
            and owner.value == window.pid)


def restore_cursor(window, position):
    if window.user.GetForegroundWindow() == window.handle and owns_window(window):
        window.user.SetCursorPos(position.x, position.y)


def activate_editor(window, evidence):
    """Wait for the test-owned window before issuing desktop input."""
    user = window.user
    if not owns_window(window):
        raise RuntimeError("Editor window no longer belongs to the test process")
    hidden = not user.IsWindowVisible(window.handle)
    minimized = bool(user.IsIconic(window.handle))
    if hidden or minimized:
        user.ShowWindow(window.handle, 9 if minimized else 5)  # SW_RESTORE or SW_SHOW
    if user.GetForegroundWindow() == window.handle and user.IsWindowVisible(window.handle):
        return
    if not hidden and not minimized:
        # Request normal activation on our visible test window. Windows can decline it.
        user.ShowWindow(window.handle, 5)
    accepted = bool(user.SetForegroundWindow(window.handle))
    for attempt in range(40):
        if user.GetForegroundWindow() == window.handle and user.IsWindowVisible(window.handle):
            if not owns_window(window):
                raise RuntimeError("Editor window changed owner while acquiring focus")
            evidence.append(dict(activated=True, attempts=attempt + 1, hidden=hidden, minimized=minimized))
            return
        time.sleep(0.05)
    status = dict(activated=False, accepted=accepted, hidden=hidden, minimized=minimized,
                  visible=bool(user.IsWindowVisible(window.handle)), hasForeground=bool(user.GetForegroundWindow()))
    evidence.append(status)
    raise AssertionError(f"Editor did not receive foreground focus, input withheld: {status}")


def run(executable, output, workflow, drop_only=False):
    output.mkdir(parents=True)
    project=output/'project'
    if workflow=='exploration': create(project)
    else: copy_asset_fixture(engine_paths.ROOT/'assets_public/scene_inspector',project)
    token=secrets.token_hex(32); endpoint_path=output/'endpoint.json'
    env=dict(os.environ,AZURE_NATIVE_TOKEN=token,AZURERENDER_EDITOR_CONFIG=str(output/'config'),
             AZURERENDER_EDITOR_DPI='1')
    # The dispatcher's hidden console must not dictate how the test window first opens.
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 1  # SW_SHOWNORMAL
    env['AZURERENDER_FOREGROUND_WINDOW'] = '1' if startup.wShowWindow else '0'
    logs=[(output/name).open('w',encoding='utf-8') for name in ('stdout.log','stderr.log')]
    process=subprocess.Popen([str(executable),'--editor-project',str(project/'project.azureproject'),'--editor-close-policy','discard',
        '--width','1280','--height','720','--validation-token-env','AZURE_NATIVE_TOKEN',
        '--validation-endpoint',str(endpoint_path),'--runtime-report',str(output/'runtime.json')],env=env,startupinfo=startup,stdout=logs[0],stderr=logs[1])
    evidence=[]
    try:
        endpoint = wait_for_endpoint(endpoint_path, process, 45)
        def call(op,**parameters):
            response=exchange(endpoint,token,dict(op=op,**parameters));assert response['passed'],response
            evidence.append(dict(op=op,parameters=parameters,response=response));return response.get('value')
        def wait(frames=5):call('wait-frames',frames=frames,timeoutMs=15000)
        def state():return json.loads(call('query',name='editor.workspace'))
        window=EditorWindow(process.pid);assert window.find()
        window.user.GetCursorPos.argtypes=[ctypes.POINTER(wintypes.POINT)]
        window.user.ClientToScreen.argtypes=[wintypes.HWND,ctypes.POINTER(wintypes.POINT)]
        window.user.SetCursorPos.argtypes=[ctypes.c_int,ctypes.c_int]
        original_cursor=wintypes.POINT();assert window.user.GetCursorPos(ctypes.byref(original_cursor))
        def post(message,wparam=0,lparam=0,settle=True):
            assert window.user.PostMessageW(window.handle,message,wparam,lparam)
            evidence.append(dict(nativeMessage=message,wparam=wparam,lparam=lparam,monotonicSeconds=time.monotonic()))
            if settle:wait()
        def key(value,down):
            code=0x1B if value=='Escape' else ord(value);scan=window.user.MapVirtualKeyW(code,0)
            post(0x100 if down else 0x101,code,1|(scan<<16)|(0 if down else (1<<30)|(1<<31)))
        class MouseInput(ctypes.Structure):
            _fields_=[('dx',wintypes.LONG),('dy',wintypes.LONG),('mouseData',wintypes.DWORD),('flags',wintypes.DWORD),('time',wintypes.DWORD),('extra',ctypes.c_size_t)]
        class InputUnion(ctypes.Union):
            _fields_=[('mouse',MouseInput)]
        class Input(ctypes.Structure):
            _fields_=[('type',wintypes.DWORD),('data',InputUnion)]
        window.user.SendInput.argtypes=[wintypes.UINT,ctypes.POINTER(Input),ctypes.c_int]
        window.user.GetForegroundWindow.restype=wintypes.HWND
        window.user.SetForegroundWindow.argtypes=[wintypes.HWND]
        window.user.IsWindowVisible.argtypes=[wintypes.HWND]
        window.user.WindowFromPoint.argtypes=[wintypes.POINT]
        window.user.WindowFromPoint.restype=wintypes.HWND
        logical_mouse=[0,0]
        def activate_window():
            activate_editor(window, evidence)
        def mouse(message,x,y,buttons=0,settle=True):
            captured=state()['navigation']['cursorCaptured']
            if captured and message==0x200:
                activate_window()
                relative=[int(x)-logical_mouse[0],int(y)-logical_mouse[1]]
                event=Input(0,InputUnion(MouseInput(relative[0],relative[1],0,1,0,0)))
                assert window.user.SendInput(1,ctypes.byref(event),ctypes.sizeof(Input))==1
                evidence.append(dict(nativeRelativeMouse=relative,inputSource='Win32 SendInput'))
            else:
                if not captured:
                    activate_window()
                    point=wintypes.POINT(int(x),int(y));assert window.user.ClientToScreen(window.handle,ctypes.byref(point))
                    assert window.user.SetCursorPos(point.x,point.y)
                post(message,buttons,(int(x)&0xffff)|((int(y)&0xffff)<<16),settle=False)
            logical_mouse[:]=[int(x),int(y)]
            if settle:wait(2)
        def click_widget(identity,settle=True):
            rect=state()['widgets'][identity];cx=rect[0]+rect[2]/2;cy=rect[1]+rect[3]/2
            mouse(0x200,cx-3,cy-3);mouse(0x200,cx,cy);mouse(0x201,cx,cy,1);mouse(0x202,cx,cy,settle=settle)
        def native_click_widget(identity,settle=True):
            for attempt in range(4):
                rect=state()['widgets'][identity]
                activate_window()
                point=wintypes.POINT(int(rect[0]+rect[2]/2),int(rect[1]+rect[3]/2))
                assert window.user.ClientToScreen(window.handle,ctypes.byref(point))
                # Refresh enter/leave state after capture release and window resizing.
                assert window.user.SetCursorPos(point.x-3,point.y-3);wait(2)
                if window.user.GetForegroundWindow() != window.handle:
                    continue
                assert window.user.SetCursorPos(point.x,point.y);wait(5 if attempt==0 else 1)
                actual=wintypes.POINT();assert window.user.GetCursorPos(ctypes.byref(actual))
                foreground=window.user.GetForegroundWindow()==window.handle and owns_window(window)
                over_editor=window.user.WindowFromPoint(actual)==window.handle
                evidence.append(dict(nativeClickTarget=identity,attempt=attempt,expectedScreen=[point.x,point.y],
                                     actualScreen=[actual.x,actual.y],foreground=foreground,overEditor=over_editor))
                if foreground and over_editor and (actual.x,actual.y)==(point.x,point.y):break
            else:raise AssertionError('Native pointer did not settle over '+identity)
            for flag in (2,4):
                event=Input(0,InputUnion(MouseInput(0,0,0,flag,0,0)))
                assert window.user.SendInput(1,ctypes.byref(event),ctypes.sizeof(Input))==1
                evidence.append(dict(nativeMouseButton=flag,target=identity,inputSource='Win32 SendInput'))
                if flag==2:wait(3)
            if settle:wait(5)
        def double_click_widget(identity):
            activate_window()
            rect=state()['widgets'][identity];cx=rect[0]+rect[2]/2;cy=rect[1]+rect[3]/2
            mouse(0x200,cx-3,cy-3);mouse(0x200,cx,cy)
            point=(int(cx)&0xffff)|((int(cy)&0xffff)<<16)
            for message,button in ((0x201,1),(0x202,0),(0x201,1),(0x202,0)):
                post(message,button,point,settle=False);wait(1)
            wait(8)
        user=window.user
        user.GetClassNameW.argtypes=[wintypes.HWND,wintypes.LPWSTR,ctypes.c_int]
        user.EnumChildWindows.argtypes=[wintypes.HWND,window.callback,wintypes.LPARAM]
        user.GetDlgCtrlID.argtypes=[wintypes.HWND]
        user.SendMessageW.argtypes=[wintypes.HWND,wintypes.UINT,wintypes.WPARAM,wintypes.LPARAM]
        user.SendMessageW.restype=wintypes.LPARAM
        user.IsWindow.argtypes=[wintypes.HWND]
        def own_dialog():
            found=[]
            def visit(handle,_):
                pid=wintypes.DWORD();user.GetWindowThreadProcessId(handle,ctypes.byref(pid))
                name=ctypes.create_unicode_buffer(256);user.GetClassNameW(handle,name,256)
                if pid.value==process.pid and name.value=='#32770' and user.IsWindowVisible(handle):found.append(handle)
                return True
            user.EnumWindows(window.callback(visit),0)
            return found[0] if found else None
        def choose(identity,path=None,via_browse=False):
            pending=None;pool=None
            if via_browse:
                activate_window();wait(10)
                click = click_widget if drop_only else native_click_widget
                click('assets.import-create')
                if identity not in state()['widgets']:
                    call('screenshot',label='native-import-missing-'+workflow);wait(5)
                    raise AssertionError('Native click did not open the import popup; inspect cursor and foreground evidence')
                click(identity,settle=False)
            else:
                pool=ThreadPoolExecutor(max_workers=1)
                purpose=identity.split('.')[0]
                pending=pool.submit(call,'edit',requestId='path-'+str(len(evidence)),commandId='path.choose',
                    parameters=dict(purpose=purpose,directory=purpose=='project',extensions=['.gltf','.glb'] if purpose=='import' else []),
                    baseVersion=json.loads(call('query',name='document.version')),timeoutMs=30000)
            deadline=time.monotonic()+15;dialog=None
            while time.monotonic()<deadline and not dialog:
                dialog=own_dialog();time.sleep(.02)
            assert dialog,'Browse must open a dialog owned by the editor'
            controls=[]
            def visit(handle,_):
                name=ctypes.create_unicode_buffer(256);user.GetClassNameW(handle,name,256)
                controls.append(dict(handle=handle,kind=name.value,id=user.GetDlgCtrlID(handle)));return True
            user.EnumChildWindows(dialog,window.callback(visit),0)
            evidence.append(dict(nativeDialog=identity,controls=controls,selected=str(path) if path else None))
            if path:
                field_id=1152 if identity=='project.browse' else 1148
                field=next(row['handle'] for row in controls if row['kind']=='Edit' and row['id']==field_id)
                value=ctypes.create_unicode_buffer(str(path))
                user.SendMessageW(field,0x0C,0,ctypes.cast(value,ctypes.c_void_p).value)
            button=next(row['handle'] for row in controls if row['kind']=='Button' and row['id']==(1 if path else 2))
            assert user.PostMessageW(button,0xF5,0,0)
            while user.IsWindow(dialog) and time.monotonic()<deadline:time.sleep(.02)
            assert not user.IsWindow(dialog),'Path selection must finish'
            if pending:
                result=pending.result(timeout=15)['value'];pool.shutdown()
                assert result['cancelled']==(path is None),result
                if path:assert Path(result['path'])==path
            wait(10)
        raw_mouse=workflow=='exploration'
        def check_viewport():
            version=json.loads(call('query',name='document.version'))
            call('edit',requestId='u12-native-mouse-mode',commandId='settings.set',baseVersion=version,
                 parameters={'name':'editor.camera.rawMouse','value':raw_mouse})
            activate_window()
            wait(20); baseline=state(); saved=call('query',name='document.contentHash')
            image=baseline['image'];x=image['x']+image['width']/2;y=image['y']+image['height']/2
            # A distinct second move refreshes GLFW/ImGui after queued enter/leave events.
            # Avoid the floating camera toolbar and the central transform handles.
            focus_x = image['x'] + 20
            focus_y = image['y'] + image['height'] * .4
            post(0x7);mouse(0x200,focus_x-3,focus_y-3);mouse(0x200,focus_x,focus_y);mouse(0x201,focus_x,focus_y,1);mouse(0x202,focus_x,focus_y)
            for value,expected in (('E',1),('R',2),('W',0),('Q',3)):
                key(value,True);key(value,False);assert state()['gizmoMode']==expected,(value,state()['gizmoMode'])
            other='ground' if workflow=='exploration' else 'asset-b'
            before_click=state()['camera'];click_widget('node.'+other)
            assert state()['camera']==before_click,'Outliner single click must only select'
            # Native click deadlines use wall time, independently of rendering speed.
            time.sleep(.35);double_click_widget('node.'+other)
            assert state()['camera']!=before_click,'Outliner double click must frame the object'
            mouse(0x200,x,y);mouse(0x204,x,y,2);assert state()['capture']['navigationButton']==1
            assert state()['navigation']['nativeCursorMode']=='disabled' and state()['navigation']['rawMouse']==raw_mouse
            before=state()['camera'];mouse(0x200,x+24,y-18,2);turned=state()
            assert turned['camera']['position']==before['position'],'Right look must preserve camera position'
            def normalized(v):
                size=math.sqrt(sum(a*a for a in v));return [a/size for a in v]
            forward=normalized([b-a for a,b in zip(before['position'],before['target'])])
            right=normalized([-forward[2],0,forward[0]])
            up=[right[1]*forward[2]-right[2]*forward[1],right[2]*forward[0]-right[0]*forward[2],right[0]*forward[1]-right[1]*forward[0]]
            direction=normalized([b-a for a,b in zip(turned['camera']['position'],turned['camera']['target'])])
            assert sum(a*b for a,b in zip(direction,right))>0 and sum(a*b for a,b in zip(direction,up))>0
            for value in ('W','E','Q'):
                start=state()['camera']['position'];key(value,True)
                assert state()['camera']['position']!=start,'Native navigation key must move: '+value
                assert state()['gizmoMode']==3,'Navigation keys must preserve the selected tool'
                key(value,False);stopped=state()['camera']['position'];wait(8)
                assert state()['camera']['position']==stopped,'Native key release must stop flight translation'
            mouse(0x205,x+image['width'],y);assert state()['capture']['navigationButton']==-1
            assert state()['navigation']['nativeCursorMode']=='normal' and not state()['navigation']['rawMouse']
            key('F',True);key('F',False)
            assert state()['camera']!=turned['camera'],'F must frame the current selection'
            mouse(0x200,x,y);mouse(0x204,x,y,2);key('W',True);post(0x8)
            assert state()['capture']['navigationButton']==-1,'Native focus loss must release capture'
            stopped=state()['camera'];wait(8);assert state()['camera']==stopped,'Native focus loss must stop flight'
            key('W',False)
            assert call('query',name='document.contentHash')==saved,'Native view navigation must preserve authored content'
            post(0x7)
            if workflow=='exploration':
                def game_focused():return json.loads(call('query',name='game.state'))['focused']
                edit=state()
                native_click_widget('play')
                assert state()['previewMode']=='play'
                assert state()['navigation']['nativeCursorMode']=='normal','Play must leave the pointer in the editor until the game image is clicked'
                assert not game_focused()
                native_click_widget('viewport.image')
                assert state()['navigation']['nativeCursorMode']=='disabled','Clicking the game image must capture the pointer'
                assert game_focused()
                key('Escape',True);key('Escape',False)
                assert state()['navigation']['nativeCursorMode']=='normal','Escape must release game capture'
                assert not game_focused()
                native_click_widget('viewport.image')
                assert state()['navigation']['nativeCursorMode']=='disabled'
                post(0x8)
                assert state()['navigation']['nativeCursorMode']=='normal','Focus loss must release game capture'
                post(0x7);wait(10)
                assert state()['navigation']['nativeCursorMode']=='normal','Focus regain must wait for an explicit click in the game image'
                assert not game_focused()
                native_click_widget('viewport.image')
                assert state()['navigation']['nativeCursorMode']=='disabled','Game capture can be explicitly regained'
                key('Escape',True);key('Escape',False)
                native_click_widget('stop')
                stopped=state()
                assert stopped['previewMode']=='edit' and stopped['navigation']['nativeCursorMode']=='normal'
                assert stopped['camera']==edit['camera'] and stopped['selection']==edit['selection']
                assert call('query',name='document.contentHash')==saved
            for width,height in ((1920,1080),(1280,720)):
                immediate=window.resize(width,height);wait(12)
                actual=window.extent();evidence.append(dict(resizeRequested=[width,height],immediate=immediate,actual=actual))
                assert actual==[width,height],actual
            return saved
        if drop_only:
            activate_window();wait(20);saved=call('query',name='document.contentHash')
        else:saved=check_viewport()
        click_widget('tab.assets')
        history_path=output/'config/path-history.json'
        choose('import.browse',via_browse=True)
        assert not history_path.exists(),'Cancel must preserve path history'
        source=output/'原生选择/cube.gltf';source.parent.mkdir()
        shutil.copyfile(engine_paths.ROOT/'assets_public/scene_inspector/assets/cube.gltf',source)
        choose('import.browse',source)
        remembered=json.loads(history_path.read_text(encoding='utf-8'))
        assert Path(remembered['directories']['import'][0])==source.parent
        choose('import.browse')
        assert json.loads(history_path.read_text(encoding='utf-8'))==remembered
        choose('project.browse',source.parent)
        assert Path(json.loads(history_path.read_text(encoding='utf-8'))['directories']['project'][0])==source.parent
        choose('project.browse')
        assert call('query',name='document.contentHash')==saved
        if workflow=='inspector':
            before_drop=state()
            popup_x,popup_y,popup_width,popup_height=before_drop['widgets']['assets.import-popup-region']
            assert popup_y>=0 and popup_y+popup_height<=720,'The compact import menu must fit inside the window'
            _,top,_,height=before_drop['widgets']['assets.drop-region']
            drop_x,drop_y=int(popup_x+popup_width/2),int(popup_y+popup_height/2)
            second_source=source.with_name('第二个模型.gltf')
            shutil.copyfile(source,second_source)
            mouse(0x200,drop_x,drop_y)
            # DROPFILES contains a client point and a double-NUL terminated filename list.
            files=(str(source),str(second_source))
            payload=struct.pack('<IiiII',20,drop_x,drop_y,0,1)+('\0'.join(files)+'\0\0').encode('utf-16-le')
            kernel=ctypes.WinDLL('kernel32')
            kernel.GlobalAlloc.argtypes=[wintypes.UINT,ctypes.c_size_t]
            kernel.GlobalAlloc.restype=ctypes.c_void_p
            kernel.GlobalLock.argtypes=[ctypes.c_void_p]
            kernel.GlobalLock.restype=ctypes.c_void_p
            kernel.GlobalUnlock.argtypes=[ctypes.c_void_p]
            kernel.GlobalFree.argtypes=[ctypes.c_void_p]
            handle=kernel.GlobalAlloc(0x42,len(payload))
            assert handle
            delivered=False
            try:
                data=kernel.GlobalLock(handle)
                assert data
                ctypes.memmove(data,payload,len(payload));kernel.GlobalUnlock(handle)
                delivered=bool(user.PostMessageW(window.handle,0x233,handle,0))
                assert delivered,'Native file drop must be delivered to the editor window'
            finally:
                if not delivered:kernel.GlobalFree(handle)
            evidence.append(dict(nativeMessage=0x233,target='assets.import-popup-region',paths=files,inputSource='Win32 WM_DROPFILES'))
            deadline=time.monotonic()+30
            while time.monotonic()<deadline:
                wait()
                receipts=[task for task in state()['tasks'] if task['source']=='asset.import-drop']
                if len(receipts)==2 and all(task['state']!='running' for task in receipts):break
            assert len(receipts)==2 and all(task['state']=='completed' for task in receipts),receipts
            assert all(not task['result']['placed'] for task in receipts), 'Every file dropped in the import popup must stay in Assets'
            receipt=receipts[-1]
            locate='task.asset-reveal.'+receipt['id']
            completed=state()
            assert 'assets.import-popup-region' not in completed['widgets'], 'An accepted file drop must expose the receipt'
            _,y,_,button_height=completed['widgets'][locate]
            assert top<=y and y+button_height<=top+height, 'The compact import receipt must fit inside the Assets panel'
            label='native-drop-receipt-before'
            call('screenshot',label=label);wait(4)
            shutil.copy2(executable.parent/'captures'/f'{label}.png',output/f'{label}.png')
            # Target the owned window directly after WM_DROPFILES has supplied its client point.
            click_widget(locate)
            imported=state()
            assert imported['contentNavigation']['selected']==[receipt['result']['asset']]
            assert imported['nodeCount']==before_drop['nodeCount'],'A native drop in the Assets panel must import without placement'
            click_widget('assets.return-to-browse')
            assert state()['contentNavigation']['selected']==before_drop['contentNavigation']['selected']
        post(0x7)
        restore_cursor(window, original_cursor)
        window.close();assert process.wait(timeout=30)==0
        summary=dict(workflow=workflow,passed=True,inputSource='Windows PostMessage + SetCursorPos + relative and dialog-click SendInput -> GLFW callbacks',physicalKeyboardMouse='NotExecuted',
            dialogOpenSources=['Native Browse button (cancel)','Registered path.choose operation (file/directory selection and cancel)'],
            nativeFileChoose=True,nativeDirectoryChoose=True,nativeCancel=True,utf8Path=True,contentPreserved=True,
            gameCaptureRecovery=True if workflow=='exploration' and not drop_only else None,
            nativeImportDrop=True if workflow=='inspector' else None)
        if not drop_only:
            summary.update(tools=True,singleOnlySelects=True,doubleFrames=True,fFrames=True,rightLook=True,flight=True,
                           flightRelease=True,outsideRelease=True,focusRelease=True,resize=True,rawMouse=raw_mouse)
        (output/'summary.json').write_text(json.dumps(summary,indent=2),encoding='utf-8')
        return summary
    finally:
        if 'original_cursor' in locals() and process.poll() is None:
            restore_cursor(window, original_cursor)
        if process.poll() is None:process.terminate();process.wait(timeout=5)
        for log in logs:log.close()
        (output/'events.json').write_text(json.dumps(evidence,indent=2),encoding='utf-8')


if __name__=='__main__':
    assert ctypes.WinDLL('user32').SetProcessDPIAware()
    parser=argparse.ArgumentParser(__doc__);parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--drop-only',action='store_true')
    args=parser.parse_args();root=args.output.resolve()/('run-'+str(time.time_ns()))
    workflows=('inspector',) if args.drop_only else ('exploration','inspector')
    results=[run(args.executable.resolve(),root/workflow,workflow,args.drop_only) for workflow in workflows]
    (root/'summary.json').write_text(json.dumps(results,indent=2),encoding='utf-8');print(json.dumps(results))
