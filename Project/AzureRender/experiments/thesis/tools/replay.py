"""Capture and verify the actual public Vulkan paths for offline replay."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from study import PATHS, digest, require, save


def capture(build, output):
    output.mkdir(parents=True)
    records, frames = [], {}
    for scene in ['fox','helmet']:
        for g, view in [('A',0),('C',0),('C',1),('C',2),('C',3),('C',4)]:
            hashes = set()
            for path in PATHS:
                with tempfile.TemporaryDirectory(dir=output) as tmp:
                    subprocess.run([build/'AzureThesisBenchmark', '--shaders', build/'shaders',
                        '--path',path,'--group',g,'--view',str(view),'--width','1280','--height','720',
                        '--scene',build/'scenes'/(scene+'.scene'),'--output',tmp,'--validation',
                        '--warmup','0','--frames','1'], check=True,timeout=60)
                    r=json.loads((Path(tmp)/'run.json').read_bytes())
                    image=Path(tmp)/'image.rgba'
                    require(r['validationErrors']==0 and r['path']==path and r['group']==g and
                            r['pose']==0 and r['view']==view and r['scene']==scene and
                            image.stat().st_size==1280*720*4, 'invalid capture')
                    sha=digest(image)
                    hashes.add(sha)
                    target=output/(sha+'.rgba')
                    if not target.exists():
                        image.replace(target)
                    key=f'{scene}-{path}-{g}-{view}'
                    frames[key]=sha
                    if view:
                        # Diagnostic channels are independent of the final outline toggle.
                        frames[f'{scene}-{path}-A-{view}']=sha
                    records.append(dict(key=key,sha256=sha,device=r['device'],driver=r['driverVersion'],
                                        scene=digest(build/'scenes'/(scene+'.scene'))))
            require(len(hashes)==1, 'replay mismatch')
    payload=''.join(f'{k} {v}\n' for k,v in frames.items()).encode()
    (output/'frames.txt').write_bytes(payload)
    (output/'frames.sha256').write_text(hashlib.sha256(payload).hexdigest(),encoding='ascii')
    save(output/'captures.json', records)


if __name__=='__main__':
    capture(*map(Path,sys.argv[1:]))
