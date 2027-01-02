"""Owned editor process and authenticated production validation client."""
import json
import os
from pathlib import Path
import secrets
import shutil
import subprocess
import time
from run_playable_long_run import NativeWindow
from validation_endpoint import exchange
from validation_endpoint import wait_for_endpoint

class EditorWindow(NativeWindow):
    """Match only the test process and the Studio shell, including renamed projects."""
    def __init__(self, pid):
        super().__init__(pid, title_prefix='')

    def find(self):
        handle = super().find()
        if handle and (self.title() == 'Azure Studio' or self.title().endswith(' — Azure Studio')):
            return handle
        self.handle = None
        return None


def panel_menu(panel, groups=None):
    if panel in ('viewport', 'outliner', 'inspector', 'assets', 'console', 'scripts', 'prefabs', 'assistance'):
        return ['menu.View', 'menu.window.general', 'panel.' + panel]
    if panel in ('environment', 'render-graph', 'gameplay-debug', 'capture', 'animation', 'problems',
                 'workbench-presets', 'ui-catalog'):
        return ['menu.View', 'menu.window.render', 'panel.' + panel]
    if panel == 'settings':
        return ['menu.Edit', 'menu.preferences']
    if panel == 'projects':
        return ['menu.File', 'menu.Projects']
    if panel == 'build':
        return ['menu.File', 'build']
    for package, panels in (groups or {}).items():
        if panel in panels:
            return ['menu.Tools', 'menu.tools.' + package, 'panel.' + panel]
    raise AssertionError(f'Panel has no active menu registration: {panel}')


class EditorHost:
    def __init__(self, executable, project, output, *, startup_timeout=45, close_policy="discard"):
        self.startup_timeout = startup_timeout
        self.executable=Path(executable)
        self.output=Path(output);self.output.mkdir(parents=True,exist_ok=True)
        self.token=secrets.token_hex(32);self.evidence=[]
        self.endpoint_file=self.output/'endpoint.json'
        self.logs=[(self.output/name).open('w',encoding='utf-8') for name in ('stdout.log','stderr.log')]
        env=dict(os.environ,AZURE_AUTHORING_TEST_TOKEN=self.token,AZURERENDER_EDITOR_CONFIG=str(self.output/'config'),AZURERENDER_EDITOR_DPI='1')
        env['AZURERENDER_BACKGROUND_WINDOW'] = '1'
        startup=subprocess.STARTUPINFO();startup.dwFlags|=subprocess.STARTF_USESHOWWINDOW;startup.wShowWindow=0
        command=[str(executable),'--editor-project',str(project),'--editor-close-policy',close_policy,'--width','1920','--height','1080',
            '--fixed-frame-step','--validation-token-env','AZURE_AUTHORING_TEST_TOKEN','--validation-endpoint',str(self.endpoint_file),'--runtime-report',str(self.output/'runtime.json')]
        self.process=subprocess.Popen(command,cwd=self.output,env=env,startupinfo=startup,stdout=self.logs[0],stderr=self.logs[1])
    def __enter__(self):
        try:
            self.endpoint = wait_for_endpoint(self.endpoint_file, self.process, self.startup_timeout)
            self.frames()
            return self
        except BaseException as error:
            self.__exit__(type(error), error, error.__traceback__)
            raise
    def __exit__(self,*_):
        try:
            if self.process.poll() is None:
                window=EditorWindow(self.process.pid)
                if window.find():window.close()
                else:self.process.terminate()
                try:self.process.wait(timeout=60)
                except subprocess.TimeoutExpired:self.process.kill();self.process.wait(timeout=10)
        finally:
            for log in self.logs:log.close()
            (self.output/'evidence.json').write_text(json.dumps(self.evidence,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
        if not any(_):
            assert self.process.returncode==0,self.process.returncode
            stdout=(self.output/'stdout.log').read_text(encoding='utf-8');stderr=(self.output/'stderr.log').read_text(encoding='utf-8')
            assert 'Allocator after unload: buffers=0 images=0' in stdout
            assert 'VUID-' not in stderr and 'Validation Error' not in stderr
    def call(self,op,passed=True,**fields):
        result=exchange(self.endpoint,self.token,dict(op=op,**fields));self.evidence.append(dict(op=op,fields=fields,response=result))
        assert result['passed']==passed,result
        return result.get('value')
    def query(self,name):return self.call('query',name=name)
    def workspace(self):return json.loads(self.query('editor.workspace'))
    def edit(self,command,passed=True,**parameters):
        result=self.call('edit',passed=passed,requestId='authoring-'+str(len(self.evidence)),commandId=command,parameters=parameters,baseVersion=json.loads(self.query('document.version')))
        return result.get('value') if passed else result
    def frames(self,count=6):
        self.call('wait-frames',frames=count,timeoutMs=30000)
    def click(self,target,**fields):
        route = [target]
        if target.startswith(('tool.', 'panel.')) or target in ('save', 'build', 'simulate'):
            state = self.workspace()
            widgets = state['widgets']
            if target not in widgets or (target.startswith('tool.') and not state['panels'][target[5:]]['open']):
                if target in ('save', 'build'):
                    route = ['menu.File', target]
                elif target == 'simulate':
                    route = ['play.options', target]
                else:
                    route = panel_menu(target.split('.',1)[1], state.get('toolGroups'))
                    if route[1] in widgets:
                        route = route[1:]
        for widget in route:
            self.call('input', event=dict(action='click', target=widget, **(fields if widget == route[-1] else {})))
            self.frames()
    def screenshot(self,label):
        self.call('screenshot',label=label);self.frames()
        source=self.executable.parent/'captures'/f'{label}.png'
        assert source.is_file(),source
        destination=self.output/f'{label}.png';shutil.copy2(source,destination)
        return destination
