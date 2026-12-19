"""Exercise the packaged client with a missing ICD and damaged evidence in a disposable copy."""
import ctypes as c
from ctypes import wintypes as w
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from PIL import ImageGrab

base, out = map(Path,sys.argv[1:])
client = out/'offline'
out.mkdir(parents=True)
shutil.copytree(base,client,ignore=shutil.ignore_patterns('scenes','arm64','shaders','tools','evidence','*.mp4'))
env=dict(os.environ,VK_DRIVER_FILES=str(out/'no-driver.json'))
env.pop('THESIS_PRIVATE_SCENE',None)
user=c.windll.user32
user.SetProcessDPIAware()
p=subprocess.Popen([client/'AzureThesisDemo.exe'],cwd=out,env=env)
hwnd=None


def screen(name,keys):
    for k in keys:
        user.SendMessageW(hwnd,0x100,ord(k),0)
    time.sleep(.25)
    image=ImageGrab.grab(window=hwnd)
    image.save(out/(name+'.png'))
    return hashlib.sha256(image.tobytes()).hexdigest()


try:
    for _ in range(120):
        h=user.FindWindowW('AzureThesisDemo',None)
        pid=w.DWORD()
        if h and user.GetWindowThreadProcessId(h,c.byref(pid)) and pid.value==p.pid:
            hwnd=h
            break
        time.sleep(.1)
    if not hwnd:
        raise RuntimeError('no window')
    time.sleep(.8)
    unavailable=screen('unavailable','')
    fox=screen('fox','L')
    comparison=screen('comparison','OD')
    helmet=screen('helmet','F')
    good=screen('pairs','R')
    assert len({unavailable,fox,comparison,helmet,good})==5
    raw=next((client/'results/raw').glob('*.json'))
    original=raw.read_bytes()
    raw.write_bytes(original+b' ')
    failed=screen('bad-digest','RR')
    raw.unlink()
    assert failed==screen('missing','RR') and failed!=good
    raw.write_bytes(original)
    assert good==screen('restored','RR')
    print('Offline transitions, corruption rejection and restoration passed')
finally:
    if hwnd:
        user.PostMessageW(hwnd,16,0,0)
    else:
        p.terminate()
    assert p.wait(timeout=15)==0
