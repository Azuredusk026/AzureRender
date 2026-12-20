"""Time display queries on a hidden GLFW window without Vulkan or a GPU context."""
import argparse
import ctypes as c
from pathlib import Path
import time

from audit import check, read
from evidence import save, sha
from fixed_shot import EDITOR, check_inputs
from switch_trial import FIXED


def sample(parent, delay):
    check_inputs(read(FIXED/"plan.json"),EDITOR)
    parent.mkdir(parents=True,exist_ok=False)
    library = EDITOR.parent/"glfw3.dll"
    dll = c.CDLL(str(library))
    dll.glfwGetVersionString.restype = c.c_char_p
    dll.glfwCreateWindow.restype = c.c_void_p
    dll.glfwCreateWindow.argtypes = [c.c_int,c.c_int,c.c_char_p,c.c_void_p,c.c_void_p]
    for name in ("glfwWindowHint","glfwGetWindowSize","glfwGetFramebufferSize","glfwGetWindowContentScale",
                 "glfwPollEvents","glfwDestroyWindow","glfwTerminate"):
        getattr(dll,name).restype = None
    check(dll.glfwInit()==1,"Unable to initialize the local GLFW")
    dll.glfwWindowHint(0x00022001,0)  # GLFW_CLIENT_API = GLFW_NO_API
    dll.glfwWindowHint(0x00020004,0)  # GLFW_VISIBLE = GLFW_FALSE
    window = c.c_void_p(dll.glfwCreateWindow(320,180,b"Study timing control",None,None))
    check(window and dll.glfwGetWindowAttrib(window,0x00020004)==0 and not dll.glfwGetCurrentContext(),
          "Control must be hidden, with no graphics context")
    x,y = c.c_int(),c.c_int()
    dx,dy = c.c_float(),c.c_float()
    version = dll.glfwGetVersionString().decode()
    clock = time.perf_counter_ns
    spans,phases = [],[]
    def mark():
        return [clock(),time.time_ns()]
    dll.glfwGetMonitors.restype = c.POINTER(c.c_void_p)
    dll.glfwGetVideoMode.restype = c.c_void_p
    dll.glfwGetWin32Window.restype = c.c_void_p
    wh=c.c_void_p(dll.glfwGetWin32Window(window))
    count=c.c_int()
    width,height = c.c_int(),c.c_int()
    px,py,wx,wy=c.byref(x),c.byref(y),c.byref(width),c.byref(height)
    mx,my=c.byref(dx),c.byref(dy)
    scale=c.windll.user32.GetDpiForWindow
    names=["poll","monitorList","mode","monitorPos","workArea","dpiMonitor","dpiWindow","nativeDpi","sleep"]
    def tick(mode):
        a=[clock()]
        def m():a.append(clock())
        dll.glfwPollEvents()
        m()
        if mode in ("all","monitors"):
            monitor=c.c_void_p(dll.glfwGetMonitors(c.byref(count))[0])
            m()
            dll.glfwGetVideoMode(monitor)
            m()
            dll.glfwGetMonitorPos(monitor,px,py)
            m()
            dll.glfwGetMonitorWorkarea(monitor,px,py,wx,wy)
            m()
            dll.glfwGetMonitorContentScale(monitor,mx,my)
        else:
            for _ in range(4):m()
        m()
        if mode in ("all","window"):
            dll.glfwGetWindowContentScale(window,mx,my)
        m()
        dpi=scale(wh)
        m()
        time.sleep(.004)
        m()
        if max(d-b for b,d in zip(a,a[1:]))>=8_000_000:
            spans.append(a)
    try:
        dll.glfwGetWindowContentScale(window,mx,my)
        print("scale",dx.value,dy.value,scale(wh),version,flush=True)
        for mode in ["monitors","native","all","window","native"]:
            start = mark()
            n=0
            while clock()-start[0]<delay*1e9:
                tick(mode)
                n+=1
            phases.append(dict(mode=mode,anchor=start,end=mark(),count=n,spans=spans))
            spans=[]
    finally:
        dll.glfwDestroyWindow(window)
        dll.glfwTerminate()
    save(parent/"metrics.json",dict(phases=phases,labels=names,version=version,glfwSha256=sha(library)))
    check_inputs(read(FIXED/"plan.json"),EDITOR)


def summary(data):
    for phase in data["phases"]:
        result = {}
        for i,key in enumerate(data["labels"]):
            spans = [(row[i+1]-row[i])/1e6 for row in phase["spans"] if row[i+1]-row[i]>30_000_000]
            if spans:
                result[key] = dict(count=len(spans),totalMs=round(sum(spans),3),maxMs=round(max(spans),3))
        yield phase["mode"],phase["count"],result


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory",type=Path)
    parser.add_argument("--sample",action="store_true")
    args = parser.parse_args()
    if args.sample:
        sample(args.directory,25)
    for item in summary(read(args.directory/"metrics.json")):
        print(*item)
