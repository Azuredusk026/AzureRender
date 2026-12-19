"""Exercise the real Windows message handlers and capture the client area."""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import sys
import time

from PIL import ImageGrab

user = c.windll.user32
user.SetProcessDPIAware()
root = Path(sys.argv[2])
root.mkdir(parents=True)
proc = subprocess.Popen([sys.argv[1]], env=dict(os.environ, THESIS_VALIDATE='1'))
window = None


def snap(name):
    time.sleep(.4)
    rect, point = w.RECT(), w.POINT()
    assert user.GetClientRect(window, c.byref(rect))
    user.ClientToScreen(window, c.byref(point))
    image = ImageGrab.grab((point.x, point.y, point.x+rect.right, point.y+rect.bottom), all_screens=True)
    image.save(root / (name+'.png'))
    return image


def key(k):
    user.SendMessageW(window, 0x100, ord(k) if isinstance(k, str) else k, 0)


try:
    for _ in range(120):
        window = user.FindWindowW('AzureThesisDemo', None)
        pid = w.DWORD()
        if window and user.GetWindowThreadProcessId(window, c.byref(pid)) and pid.value == proc.pid:
            break
        window = None
        time.sleep(.1)
    else:
        raise RuntimeError('window unavailable')
    time.sleep(1)
    key(36)
    initial = snap('home')
    key('O')
    assert initial.tobytes() != snap('outline').tobytes()
    user.SendMessageW(window, 0x201, 1, (int(initial.height*.56)<<16)+int(initial.width*.4))
    snap('zoom')
    key(36)
    for k in '123D':
        key(k)
    snap('compare')
    user.ShowWindow(window, 6)
    assert user.IsIconic(window)
    user.ShowWindow(window, 9)
    user.SetWindowPos(window, 0, 40, 40, 1000, 700, 0)
    key(27)
    key('V')
    snap('resized')
    for k in sys.argv[3:]:
        key(int(k[1:]) if k.startswith('#') else k)
        snap('step-'+k)
finally:
    if window:
        user.PostMessageW(window, 16, 0, 0)
    else:
        proc.terminate()
    assert proc.wait(timeout=10) == 0
