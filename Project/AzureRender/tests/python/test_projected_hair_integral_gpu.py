"""Compare projected-hair pixel integration with independent 4x sampling."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import numpy as np
from PIL import Image
from fixtures.hair_integral import fixture


def linear(pixels):
    a=pixels.astype(float)/255
    return np.where(a<=.04045,a/12.92,((a+.055)/1.055)**2.4)


def run(player,output,validation,selected=None):
    output.mkdir(parents=True,exist_ok=False);digest=hashlib.sha256(player.read_bytes()).hexdigest()
    report=dict(schemaVersion=1,status='running',playerSha256=digest,captures=[],quality=[])
    try:
        for name,coupled,line_diffuse,incident,composed in (('primary',False,False,False,False),('coupled',True,False,False,False),('line',True,True,False,False),('incident',True,False,True,False),('composed',True,False,False,True)):
            if selected and name not in selected:continue
            images={}
            for kind,scale,integrated in (('source',1,False),('integral',1,True),('reference',4,False)):
                folder=output/f'{name}-{kind}';project=fixture(folder,coupled,integrated,line_diffuse,incident,composed)
                command=[str(player),'--project',str(project),'--width',str(128*scale),'--height',str(128*scale),
                    '--capture-dir',str(folder/'frames'),'--capture-frames','1','--fixed-frame-step',
                    '--qa-camera','scene','--qa-light','scene','--qa-isolation','direct-diffuse' if line_diffuse else 'hair-kk','--qa-exposure','-4']
                if coupled:command+=['--disable-bindless','--disable-compute-skinning']
                (folder/'command.json').write_text(json.dumps(command,indent=2))
                with (folder/'player.log').open('w',encoding='utf-8') as log:
                    subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=120)
                manifest=json.loads((folder/'frames/capture_manifest.json').read_text(encoding='utf-8-sig'))
                assert manifest['pixelIntegralPipelineCount']==(8 if integrated else 0),(kind,manifest['pixelIntegralPipelineCount'])
                log=(folder/'player.log').read_text(encoding='utf-8',errors='replace')
                assert not re.search(r'VUID-|Validation (?:Error|Warning)|\[error\]',log),name
                assert 'Allocator after unload: buffers=0 images=0' in log,name
                assert ('Validation layer: enabled' in log)==(validation=='enabled'),name
                path=folder/'frames/frame_000000.png';pixels=np.asarray(Image.open(path).convert('RGB'))
                assert pixels.max()<255,('Radiometric reference must remain unsaturated',name,kind)
                images[kind]=linear(pixels)
                report['captures'].append(dict(name=name,kind=kind,imageSha256=hashlib.sha256(path.read_bytes()).hexdigest()))
            ref=images['reference'].reshape(128,4,128,4,3).mean((1,3))
            for side,box in [('left',(32,32,59,96)),('right',(69,32,96,96))]:
                x0,y0,x1,y1=box;reference=ref[y0:y1,x0:x1];source=images['source'][y0:y1,x0:x1];candidate=images['integral'][y0:y1,x0:x1]
                energy=float(reference.sum());assert energy>1
                ratio=float(candidate.sum()/energy);source_ratio=float(source.sum()/energy)
                source_error=float(np.abs(source-reference).mean());error=float(np.abs(candidate-reference).mean())
                assert source_error>1e-6,('Source control must exhibit a measurable footprint error',name,side,source_error)
                report['quality'].append(dict(name=name,side=side,energyRatio=ratio,sourceEnergyRatio=source_ratio,
                    meanAbsoluteError=error,sourceMeanAbsoluteError=source_error,errorRatio=error/source_error))
                if not coupled:assert abs(source_ratio-1)>.02,('Source control must expose nonlinear footprint aliasing',side,source_ratio)
                assert abs(ratio-1)<=.02,('Integrated response must retain reference energy within 2 percent',name,side,ratio)
                assert error/source_error<=.8,('Integration must reduce reference error to at most 80 percent',name,side,error/source_error)
        assert hashlib.sha256(player.read_bytes()).hexdigest()==digest;report['status']='passed'
    except Exception as error:report.update(status='failed',error=str(error));raise
    finally:(output/'result.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report['quality']))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable',type=Path,required=True);parser.add_argument('--output',type=Path)
    parser.add_argument('--validation',choices=('enabled','disabled'),required=True)
    parser.add_argument('--case',choices=('primary','coupled','line','incident','composed'),action='append');args=parser.parse_args()
    if args.output:run(args.executable.resolve(),args.output.resolve(),args.validation,args.case)
    else:
        with tempfile.TemporaryDirectory(prefix='azure-hair-integral-') as temporary:
            run(args.executable.resolve(),Path(temporary)/'captures',args.validation,args.case)
