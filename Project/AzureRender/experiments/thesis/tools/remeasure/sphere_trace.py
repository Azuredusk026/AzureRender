"""Capture and replay the off-screen sphere verification outside timed trials."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

CALLS = ('Draw','BeginRenderPass','NextSubpass','BeginRendering','SetRenderingAttachmentLocations',
         'SetRenderingInputAttachmentIndices','PipelineBarrier')
PATHS = ('traditional','subpasses','drlr')


def worker(root):
    import renderdoc as rd
    reports = []
    for p in PATHS:
        file, = (root/p).glob('*.rdc')
        cap = rd.OpenCaptureFile()
        if cap.OpenFile(str(file),'',None)!=rd.ResultCode.Succeeded:
            raise RuntimeError('file open')
        status, controller = cap.OpenCapture(rd.ReplayOptions(),None)
        if status!=rd.ResultCode.Succeeded:
            raise RuntimeError(str(status))
        try:
            structured = controller.GetStructuredFile()
            counts = {k:0 for k in CALLS}
            barriers = []
            for c in structured.chunks:
                for k in CALLS:
                    if c.name in ('vkCmd'+k,'vkCmd'+k+'KHR'):
                        counts[k]+=1
                if c.name=='vkCmdPipelineBarrier':
                    keys=('srcStageMask','dstStageMask','dependencyFlags','imageMemoryBarrierCount','memoryBarrierCount')
                    barriers.append({n:c.FindChild(n).AsInt() for n in keys if c.FindChild(n) is not None})
            reports.append(dict(path=p,counts=counts,barriers=barriers,
                sha256=hashlib.sha256(file.read_bytes()).hexdigest(),version=rd.GetVersionString(),
                messages=[msg.description for msg in controller.GetDebugMessages()][:6]))
        finally:
            controller.Shutdown()
            cap.Shutdown()
    (root/'calls.json').write_text(json.dumps(reports,indent=2),encoding='utf8')


def capture(base,rd):
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'npr_study'))
    from run import startup
    root = base/'sphere-trace'
    root.mkdir(exist_ok=True)
    env = dict(os.environ,VK_LOADER_LAYERS_DISABLE='~implicit~',VK_LOADER_DRIVERS_SELECT='*nv-vk64*',
               VK_IMPLICIT_LAYER_PATH=str(rd),VK_LAYER_PATH=str(rd),
               VK_LOADER_LAYERS_ALLOW='VK_LAYER_RENDERDOC_Capture',VK_INSTANCE_LAYERS='VK_LAYER_RENDERDOC_Capture')
    for path in PATHS:
        dest = root/path
        dest.mkdir(exist_ok=True)
        if not list(dest.glob('*.rdc')):
            subprocess.run([base/'desktop/AzureThesisBenchmark.exe','--path',path,'--width','128','--height','128',
                '--renderdoc',rd/'renderdoc.dll','--capture',dest/'frame','--shaders',base/'desktop/shaders',
                '--output',dest,'--frames','1','--warmup','0'],env=env,cwd=dest,check=True,timeout=30)
    runenv = dict(os.environ,AZURE_SPHERE_TRACE=str(root),VK_LOADER_LAYERS_DISABLE='~implicit~')
    with (root/'replay.log').open('w') as log:
        subprocess.run([rd/'qrenderdoc.exe','--python',Path(__file__).resolve()],cwd=root,env=runenv,
                       startupinfo=startup(True),timeout=100,stdout=log,stderr=log,check=True)
    records = json.loads((root/'calls.json').read_bytes())
    expected = [(3,3,0,0,0,0,0),(3,2,1,0,0,0,0),(3,1,0,1,1,1,3)]
    for row,values in zip(records,expected,strict=True):
        print(row['path'],row['counts'],row['barriers'])
        if tuple(row['counts'][k] for k in CALLS)!=values:
            raise ValueError(row)
    if len({(root/r['path']/'image.rgba').read_bytes() for r in records})!=1:
        raise ValueError('image mismatch')


if 'AZURE_SPHERE_TRACE' in os.environ:
    import traceback
    folder = Path(os.environ['AZURE_SPHERE_TRACE'])
    try:
        worker(folder)
    except BaseException:
        (folder/'failure.log').write_text(traceback.format_exc(),encoding='utf8')
        os._exit(1)
    os._exit(0)
elif __name__=='__main__':
    capture(Path(sys.argv[1]),Path(sys.argv[2]))
