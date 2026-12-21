from pathlib import Path
import argparse
import csv
import os
from statistics import median
root=Path(__file__).resolve().parents[2]
evidence=root/'evidence'
def load_csv(x):
    with (evidence/x).open(encoding='utf-8-sig',newline='') as f:
        return list(csv.DictReader(f))
sphere=load_csv('2026-12-20-review/pairs.csv')
fixed=load_csv('2026-12-20-npr-blocks/contrasts.csv')
switched=load_csv('2026-12-20-npr-switches/pairs.csv')
pairs=['S/T','D/T','D/S']
devices=['pixel6','pixel7','rtx4060']
design=[('1080','low'),('1080','high'),('1440','low'),('1440','high')]
def data(dev,c,load=None,match=False):
    q=[x for x in sphere if x['device']==dev and x['comparison']==c]
    if match:
        original={(x['height'],x['mesh'],x['block'],x['order']) for x in data('pixel6',c)}
        q=[x for x in q if (x['height'],x['mesh'],x['block'],x['order']) in original]
        assert len(q)==14
    if load:
        q=[x for x in q if (x['height'],x['mesh'])==load]
    return sorted(q,key=lambda x:int(x['block']))
def values(rows,key):
    return [float(x[key]) for x in rows]
def mid(rows,key='gpuPercent'):
    return median(values(rows,key))
def signed(n,digits=2):
    return f'{n:+.{digits}f}'.replace('-','−')
def alt(rows,c,k):
    keys=[['localGpu_delta','frameGpu_delta','cpuRecording_delta'],['localGpuMs_delta','frameGpuMs_delta','cpuUs_delta']]
    return values([x for x in rows if x['contrast']==c],keys[int(rows is switched)][k])

from reportlab.pdfgen.canvas import Canvas
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.pdfbase import pdfmetrics
from reportlab.lib.colors import HexColor
import pypdfium2 as pdf
from io import BytesIO
parser = argparse.ArgumentParser(description="Rebuild Figures 3.5 and 4.7–4.9 from the archived measurements.")
parser.add_argument("output", type=Path, help="New output directory")
font_directory = Path(os.environ["WINDIR"])/"Fonts" if "WINDIR" in os.environ else None
parser.add_argument("--font-regular", type=Path, default=font_directory/"arial.ttf" if font_directory else None)
parser.add_argument("--font-bold", type=Path, default=font_directory/"arialbd.ttf" if font_directory else None)
args = parser.parse_args()
if not all(font is not None and font.is_file() for font in (args.font_regular,args.font_bold)):
    parser.error("Supply the Arial regular and bold TTF files with --font-regular and --font-bold.")
study=args.output
study.mkdir(exist_ok=False)
pdfmetrics.registerFont(TTFont('A',str(args.font_regular)))
pdfmetrics.registerFont(TTFont('B',str(args.font_bold)))
ink='#172231'
slate='#46576a'
blue='#26558c'
orange='#b44920'
pale='#e6ebf0'
grid='#c9d2dc'
white='#ffffff'
W=408
def page(ht):
    global c,h,b
    h=ht
    b=BytesIO()
    c=Canvas(b,pagesize=(W,h),invariant=True)
def finish(tag):
    c.showPage()
    c.save()
    d=pdf.PdfDocument(b.getvalue())
    d[0].render(scale=5).to_pil().save(study/(tag+'.png'),dpi=(360,360))
    d[0].render(scale=2).to_pil().save(study/(tag+'_check.png'))
    d.close()
def txt(x,y,s,z=9,col=ink,anchor='m',bold=False):
    s=str(s)
    f='B' if bold else 'A'
    width=pdfmetrics.stringWidth(s,f,z)
    x-={'m':0.5,'l':0,'r':1}[anchor]*width
    assert -1<=x and x+width<=409,(x,s,width)
    c.setFont(f,z)
    c.setFillColor(HexColor(col))
    c.drawString(x,h-y-z*.34,s)
def ln(x,y,x1,y1,col=grid,w=.56):
    c.setLineWidth(w)
    c.setStrokeColor(HexColor(col))
    c.line(x,h-y,x1,h-y1)
def rect(x,y,w,dy,col):
    c.setFillColor(HexColor(col))
    c.rect(x,h-y-dy,w,dy,stroke=0,fill=1)
def dot(x,y,style=0,sz=2.8):
    c.setStrokeColor(HexColor([blue,orange,slate][style]))
    c.setFillColor(HexColor([blue,orange,slate][style]))
    c.setLineWidth(1.2)
    if style==0:
        c.circle(x,h-y,sz-.45,fill=0,stroke=1)
    elif style==1:
        c.rect(x-sz+.3,h-y-sz+.3,sz*2-.6,sz*2-.6,fill=1,stroke=0)
    else:
        p=c.beginPath()
        p.moveTo(x,h-y+sz+.6)
        p.lineTo(x-sz-.5,h-y-sz+.2)
        p.lineTo(x+sz+.5,h-y-sz+.2)
        p.close()
        c.drawPath(p,stroke=0,fill=1)
def marker(x,y,s,style):
    dot(x,y,style)
    txt(x+8,y,s,9,ink,'l')
def bracket(x,x1,y,s,color):
    ln(x,y,x1,y,color,.96)
    for a in [x,x1]: ln(a,y-3,a,y+3,color,.96)
    txt((x+x1)/2,y-9,s,9,color,'m',True)
def lead(x,x1,y):
    ln(x,y,x1,y,slate,.92)
    ln(x1-3,y-2,x1,y,slate,.92)
    ln(x1-3,y+2,x1,y,slate,.92)
def diagram():
    page(185)
    bracket(3,405,14,'Whole-frame GPU interval',ink)
    bracket(100,309,36,'Local GPU and CPU recording intervals',blue)
    for x,w,label,a,d in [(3,87,'Preparation','Skinning, shadow,','opaque snapshot'),(100,92,'Material draws','Surface colour,','normal and mask'),(216,93,'Lighting','Same-pixel bands','and rim light'),(319,86,'Later draws','Outline, spatial','AA and editor')]:
        local=90<x<310
        rect(x,46,w,45,'#eaf1fa' if local else '#f0f2f5')
        txt(x+w/2,55,label,9,blue if local else ink,'m',True)
        txt(x+w/2,69,a,8.6)
        txt(x+w/2,80.5,d,8.6)
    lead(90,99,68)
    lead(192,215,68)
    lead(309,318,68)
    ln(204,74,204,100,blue,1)
    ln(204,100,4,100,blue,.8)
    for j,(tag,label,s) in enumerate([('T','Separate passes','End the first pass and fetch two textures in the next.'),('S','Subpasses','Advance to the next subpass and read two inputs.'),('D','DRLR','Insert a regional dependency and read inputs in place.')]):
        y=112+19*j
        txt(6,y,tag,9.5,blue,'l',True)
        txt(22,y,label,9,ink,'l',True)
        txt(111,y,s,9,ink,'l')
        ln(4,y+9.5,404,y+9.5,grid)
    txt(204,174,'The normal remains available to the screen-space outline in all three paths.',8.9,slate)
    finish('flow')
def phones():
    page(231)
    marker(68,9,'Pixel 6',0)
    marker(158,9,'Pixel 7',1)
    marker(243,9,'RTX 4060 Laptop',2)
    txt(3,32,'Sphere',9,ink,'l',True)
    txt(3,43,'workload',9,ink,'l',True)
    for j,lab in enumerate(['S/T','D/T','D/S']):
        x0=68+j*115
        conv=lambda v:x0+53+v*2.00
        txt(conv(0),35,lab,10,ink,'m',True)
        for g in [-20,-10,0,10,20]:
            x=conv(g)
            ln(x,48,x,190,grid if g else slate,.52 if g else .86)
            if g%20==0:txt(x,199,str(g).replace('-','−') if g<1 else '+20',8.5,slate)
        for i,load in enumerate(design):
            yy=65+i*36
            if j==0:
                txt(3,yy-5,load[0]+'p',9,ink,'l',True)
                txt(3,yy+6,load[1],9,slate,'l')
            if i:ln(x0,yy-18,x0+106,yy-18,pale)
            for k,d in enumerate(devices):
                val=mid(data(d,lab,load))
                x=conv(val)
                ypos=yy+(k-1)*8.4
                ln(conv(0),ypos,x,ypos,[blue,orange,slate][k],.84)
                dot(x,ypos,k)
    txt(204,218,'Median paired change in mean GPU time (%)',9.1,ink,'m',True)
    finish('phone')
def windows():
    page(302)
    marker(82,10,'First 200 frames',0)
    marker(226,10,'Last 200 frames',1)
    xx=lambda v: 222+2.92*v
    txt(1,27,'Block',8.8,ink,'l',True)
    for v in range(-60,61,20):
        x=xx(v)
        txt(x,27,f'{v:+}'.replace('-','−') if v else '0',8.5,slate)
        ln(x,36,x,275,grid if v else slate,.52 if v else .88)
    for j,x in enumerate(data('pixel7','D/S')):
        y=42+j*11.9
        u,v=[float(x[k]) for k in ['firstPercent','lastPercent']]
        txt(19,y,x['block'],8.75,ink,'r')
        ln(xx(u),y-1.25,xx(v),y+1.25,slate,1.02)
        dot(xx(u),y-1.25,0,2.65)
        dot(xx(v),y+1.25,1,2.63)
    txt(219,291,'Change in mean GPU time from subpasses to DRLR (%)',9,ink,'m',True)
    finish('windows')
def inter():
    page(283)
    txt(3,11,'Unit',9,ink,'l',True)
    for j,(label,ticks) in enumerate([('Material and lighting (ms)',[-.6,-.4,-.2,0,.2]),('Whole frame (ms)',[-4,-3,-2,-1,0,1])]):
        x0=38+j*188
        scale=lambda v:x0+5+165*(v+(.67 if j==0 else 4.17))/(1.000 if j==0 else 5.41)
        txt(x0+88,11,label,9,ink,'m',True)
        for g in ticks:
            x=scale(g)
            for y0,y1 in [(44,168),(197,260)]:ln(x,y0,x,y1,grid if g else slate,.52 if g else .86)
            txt(x,271,(f'{g:+}'.replace('-','−') if g else '0'),8.4,slate)
        for k,(arr,start,name) in enumerate([(fixed,50,'Independent starts, 12 blocks'),(switched,203,'Within-process changes, 6 launches')]):
            if j==0:
                rect(2,start-25,404,16,'#edf1f5')
                txt(7,start-17,name,8.9,ink,'l',True)
            for t,v in enumerate(alt(arr,'D/S',j)):
                y=start+10.05*t
                if j==0:txt(20,y,t+1,8.6,ink,'r')
                ln(scale(0),y,scale(v),y,blue if not k else orange,.9)
                dot(scale(v),y,k)
    finish('character')
diagram()
phones()
windows()
inter()
