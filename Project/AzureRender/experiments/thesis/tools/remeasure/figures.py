"""Generate the replacement in-line figures from the verified runs and GPU readbacks."""
import csv
import json
import math
import sys
from pathlib import Path
from statistics import median
from functools import lru_cache
from PIL import Image, ImageDraw, ImageFont
from itertools import groupby

root = Path(sys.argv[1])
output = root/'art'
output.mkdir(exist_ok=True)
results = json.loads((root/'spheres/results.json').read_bytes())
devices = ['mi14','rtx4060']
names = ['Xiaomi 14, Turnip', 'RTX 4060 Laptop']
paths = ['traditional','subpasses','drlr']
labels = ['Conv.','Subp.','DRLR']
loads = list(results['mi14']['loads'])
pairs = ['S/T','D/T','D/S']
blue, orange = '#15549A','#B74415'
colours = ['#536780',blue,orange]
ink, label, line = '#102339','#41556B','#CFD9E5'
W = 1800

@lru_cache(None)
def font(size,bold):
    return ImageFont.truetype('C:/Windows/Fonts/arial'+('bd' if bold else '')+'.ttf',size)

def canvas(height):
    global img,pen,H
    H=height
    img=Image.new('RGB',(W,H),'white')
    pen=ImageDraw.Draw(img)

def text(x,y,msg,size=32,bold=False,fill=ink,anchor='mm'):
    f=font(size,bold)
    bb=pen.textbbox((round(x),round(y)),str(msg),font=f,anchor=anchor)
    if bb[0]<-2 or bb[2]>W+2 or bb[1]<-2 or bb[3]>H+2:
        raise ValueError((msg,bb,W,H))
    pen.text((round(x),round(y)),str(msg),fill,font=f,anchor=anchor)

def stroke(pts,colour=line,width=3):
    pen.line(pts,fill=colour,width=width)

def dot(x,y,c,size=10,kind=0):
    box=(x-size,y-size,x+size,y+size)
    if kind==0: pen.ellipse(box,fill='white',outline=c,width=5)
    elif kind==1: pen.rectangle(box,fill=c)
    elif kind==2: pen.polygon(((x,y-size-3),(x+size+2,y+size),(x-size-2,y+size)),fill=c)
    else: pen.ellipse(box,fill=c)

def save(index):
    img.save(output/f'image{index}.png',dpi=(317,317),optimize=True)

def header(y, words, devices_mode=True):
    if devices_mode:
        for j,x in enumerate([390,1220]):
            dot(x,y,[blue,orange][j],13,j)
            text(x+31,y,names[j],38,True,anchor='lm')
    else:
        text(900,y,words,41,True)

def architecture():
    # The final contour pass remains separate in every capture.
    calls = json.loads((root/'sphere-trace/calls.json').read_bytes())
    if [(x['counts']['BeginRenderPass'],x['counts']['BeginRendering']) for x in calls]!=[(3,0),(2,0),(1,1)]:
        raise ValueError('unexpected rendering scopes')
    canvas(800)
    for x,title in zip([236,830,1497],['Path','Geometry to lighting','Lighting to contour']):
        text(x,60,title,44,True)
    for i,(name,how,detail,barrier) in enumerate([
        ('Conventional','Two render passes','Sampled images','External dependency'),
        ('Subpasses','Two subpasses in one pass','Local input attachments','External dependency'),
        ('DRLR','One dynamic rendering scope','Local reads after a barrier','Image barriers')]):
        y=126+i*228
        pen.rectangle((8,y,1792,y+190),fill=['#F0F3F7','#ECF2FA','#FBF0E8'][i])
        pen.rectangle((8,y,23,y+190),fill=colours[i])
        text(232,y+95,name,42,True,fill=colours[i])
        for x in [448,1210]:
            stroke((x,y+26,x,y+164),'#B4C2D1',3)
        text(830,y+65,how,42,True)
        text(830,y+126,detail,40,fill=label)
        text(1498,y+65,barrier,42,True)
        text(1498,y+126,'Sampled images',40,fill=label)
    save(2)

    canvas(585)
    counts=[len(results[dev]['runs']) for dev in devices]
    if counts!=[60,60]:
        raise ValueError('acquisition plan incomplete')
    data=[
        ('Paired block','Fix device and driver','Fix resolution and mesh','Randomise path order'),
        ('Three processes','One path per process','300 warm-up frames','1,000 measured frames'),
        ('Run checks','Check power and heat','Match the RGBA digest','Pair timings by block')]
    for i,(heading,*actions) in enumerate(data):
        x=12+610*i
        pen.rectangle((x,16,x+553,420),fill='#EDF2F8')
        pen.rectangle((x,16,x+553,28),fill=blue)
        text(x+276,102,heading,46,True,fill=blue)
        for j,msg in enumerate(actions):
            text(x+276,200+j*78,msg,41)
        if i<2:
            stroke((x+556,216,x+599,216),orange,6)
            stroke((x+582,197,x+601,216,x+582,235),orange,6)
    text(900,476,'Two devices  ×  four workloads  ×  five repeats  =  40 paired blocks',42,True)
    text(900,550,'120 accepted launches. Pilot runs and interrupted attempts are excluded.',38,fill=label)
    save(5)

    canvas(816)
    def bracket(left,right,y,title,colour):
        stroke([left,y-15,left,y+15],colour,5)
        stroke([right,y-15,right,y+15],colour,5)
        stroke([left,y,right,y],colour,5)
        text((left+right)/2,y-48,title,40,True,fill=colour)
    bracket(10,1790,84,'Whole-frame GPU time',ink)
    bracket(456,1344,198,'Local GPU and CPU recording times',blue)
    for i,(title,line1,line2) in enumerate([
          ('Preparation','Skinning, shadows','and snapshot'),
          ('Materials','Surface colour,','normal and mask'),
          ('Lighting','Toon bands','and rim light'),
          ('Later draws','Outline, AA','and editor')]):
        x=9+450*i
        pen.rectangle((x,243,x+430,435),fill='#E6EFFA' if i in [1,2] else '#F0F3F7')
        text(x+215,284,title,42,True,fill=blue if i in [1,2] else ink)
        text(x+215,344,line1,39)
        text(x+215,392,line2,39)
    for i,(name,change) in enumerate([
        ('Separate passes','End the material pass and sample two textures in the next pass.'),
        ('Subpasses','Advance to the next subpass and read two input attachments.'),
        ('DRLR','Map two inputs and issue a barrier for reads at the same pixel.')]):
        y=495+i*88
        text(35,y,name,39,True,fill=colours[i],anchor='lm')
        text(463,y,change,39,anchor='lm')
        stroke((12,y+44,1788,y+44),line,3)
    text(900,770,'All paths preserve the normal image for the outline filter and anti-aliasing.',39,fill=label)
    save(6)

def screens():
    canvas(793)
    text(900,46,'960 triangles   /   128 × 128 pixels   /   RTX 4060 Laptop',40,True)
    for i,p in enumerate(paths):
        x=306+i*594
        text(x,118,('Conventional','Subpasses','DRLR')[i],39,True)
        data=(root/f'sphere-trace/{p}/image.rgba').read_bytes()
        im=Image.frombytes('RGBA',(128,128),data).convert('RGB')
        img.paste(im.resize((550,550),Image.Resampling.NEAREST),(x-275,164))
    text(900,758,'All three paths returned identical RGBA bytes.',35,fill=label)
    save(3)
    canvas(828)
    for i,p in enumerate(paths):
        x=446+i*541
        text(x,43,('Conventional','Subpasses','DRLR')[i],40,True)
        for j,w in enumerate([1920,2560]):
            y=98+j*374
            if i==0: text(84,y+148,['1080p','1440p'][j],36,True)
            file=root/f'desktop-validation/{w}-high-{p}/image.rgba'
            im=Image.frombytes('RGBA',(w,w*9//16),file.read_bytes()).convert('RGB')
            img.paste(im.resize((523,294),Image.Resampling.LANCZOS),(x-261,y))
    save(4)

def traffic():
    canvas(1035)
    header(52,'Estimated attachment traffic (MiB per frame)',False)
    for j,x in enumerate([265,984]):
        pen.rectangle((x,114,x+49,145),colours[j])
        text(x+68,129,('Full store and read','Ideal local reuse')[j],36,fill=label,anchor='lm')
    y=lambda v:905-v*2.24
    for v in range(0,301,50):
        stroke((155,y(v),1770,y(v)),line if v else label)
        text(128,y(v),v,33,anchor='rm')
    for j,w in enumerate([1920,2560]):
        centre=550+787*j
        text(centre,978,f'{w} × {w*9//16}',40,True)
        for k,bpp in enumerate([80,64]):
            v=bpp*w*(w*9//16)/2**20
            x=centre+(-1 if k==0 else 1)*146
            pen.rectangle((x-126,y(v),x+126,902),fill=colours[k])
            text(x,y(v)-35,f'{v:.2f}',38,True)
    save(7)

def rows(key,load):
    runs=results[key]['runs']
    return [[next(q for q in group if q['path']==p) for p in paths]
            for _,g in groupby((q for q in runs if q['load']==load),lambda q:q['block'])
            for group in [list(g)]]

def tick(v,step):
    decimals=max(0,1-math.floor(math.log10(step)))
    return f'{v:.{decimals}f}'

def panels(metric,index):
    canvas(1944)
    heading=['Mean GPU time (ms)','GPU time at the 95th percentile (ms)','Mean CPU recording time (µs)',
             'Within-run GPU variance (ms²)'][metric]
    header(38,heading,False)
    for n,name in enumerate(names):text(480+n*887,111,name,40,True,blue if n==0 else orange)
    for i,load in enumerate(loads):
        for j,d in enumerate(devices):
            x,top=188+j*886,225+425*i
            right=x+672
            bottom=top+265
            text((x+right)/2,top-47,load.replace('p ','p, '),35,True)
            group=rows(d,load)
            series=[[r['metrics'][metric]*(1000 if metric==2 else 1) for r in g] for g in group]
            vals=[v for row in series for v in row]
            if metric!=3:
                lo,hi=min(vals),max(vals)
                step=(hi-lo)/2
                span=hi-lo
                y=lambda v:bottom-17-(v-lo)/span*231
                ticks=[(v,tick(v,step)) for v in (lo,lo+step,hi)]
                points=[x+82,x+336,x+590]
                xlabel=labels
            else:
                low=math.floor(math.log10(min(vals)))
                high=math.ceil(math.log10(max(vals)))
                y=lambda v:bottom-10-(math.log10(v)-low)/(high-low)*245
                ticks=[(10**a,str(a).replace('-','−')) for a in range(low,high+1)]
                points=[x+554,x+91,x+169]
                xlabel=['126.56' if i<2 else '225.00','158.20' if i<2 else '281.25']
            for v,msg in ticks:
                stroke((x,y(v),right,y(v)),line,2)
                if metric==3:
                    text(x-52,y(v),'10',31,fill=label,anchor='rm')
                    text(x-51,y(v)-12,msg,24,fill=label,anchor='lm')
                else:
                    text(x-16,y(v),msg,31,fill=label,anchor='rm')
            if metric!=3:
                for s in series:
                    stroke([(points[k],y(v)) for k,v in enumerate(s)],'#A5B4C6',4)
                for k,pos in enumerate(points):
                    text(pos,bottom+44,xlabel[k],34)
                for s in series:
                    for k,v in enumerate(s):dot(points[k],y(v),colours[k],10,k)
            else:
                for b,s in enumerate(series):
                    for k,v in enumerate(s):dot(points[k]+(b-2)*14,y(v),colours[k],10,k)
                for pos,txt in zip([x+130,x+554],xlabel): text(pos,bottom+44,txt,34)
            stroke((x,top,x,bottom,right,bottom),label,3)
    if metric==3:
        text(900,1850,'Estimated traffic (MiB per frame), Logarithmic vertical axes',34,True)
        for k,txt in enumerate(['Conventional','Subpasses','DRLR']):
            x=275+525*k;dot(x,1914,colours[k],12,k);text(x+30,1914,txt,34,anchor='lm')
    else:
        text(900,1880,'Each line links one paired block. Vertical scales vary by panel.',35,fill=label)
    save(index)

def ratio_panels():
    canvas(1326)
    header(44,'Change in mean GPU time from subpasses to DRLR (%)',False)
    header(119,'')
    for i,load in enumerate(loads):
        left,top = 144+886*(i%2),238+540*(i//2)
        right,bottom=left+706,top+370
        text((left+right)/2,top-54,load.replace('p ','p, '),40,True)
        y = lambda v: bottom-(v+10)*(bottom-top)/35
        for v in range(-10,26,5):
            stroke((left,y(v),right,y(v)),line if v else label,3 if v else 4)
            text(left-22,y(v),str(v).replace('-','−'),32,anchor='rm')
        for j,d in enumerate(devices):
            centre=left+175+j*356
            color=[blue,orange][j]
            values=[100*(a[2]['metrics'][0]/a[1]['metrics'][0]-1) for a in rows(d,load)]
            mid=median(values)
            stroke((centre-132,y(mid),centre+132,y(mid)),color,6)
            for k,v in enumerate(values):dot(centre+(k-2)*54,y(v),color,14,j)
            text(centre,bottom+47,f'{mid:+.2f}'.replace('-','−'),39,True,color)
    text(900,1284,'Dots and squares show five blocks in order. Bars and labels give medians.',35,fill=label)
    save(11)

def contrast_plot():
    canvas(1019)
    header(46,'Change in mean GPU time (%)',False)
    header(122,'')
    x = lambda v: 620+(v+16)*34
    for v in range(-15,16,5):
        stroke((x(v),186,x(v),916),line if v else label,3 if v else 4)
        text(x(v),962,str(v).replace('-','−'),34)
    for i,key in enumerate(pairs):
        y=222+i*251
        if i: stroke((10,y-47,1778,y-47),line,3)
        text(25,y+82,['Subp. / Conv.','DRLR / Conv.','DRLR / Subp.'][i],38,True,anchor='lm')
        for j,load in enumerate(loads):
            pos=y+54*j
            text(555,pos,load,34,fill=label,anchor='rm')
            xx=[x(results[d]['loads'][load][key][0]['pct']['med']) for d in devices]
            stroke([xx[0],pos-7,xx[1],pos+7],'#8A9CB3',5)
            dot(xx[0],pos-7,blue,13)
            dot(xx[1],pos+7,orange,11,1)
    save(13)

def windows_plot():
    canvas(1331)
    header(43,'Xiaomi 14 with Turnip, DRLR relative to subpasses (%)',False)
    for j,msg in enumerate(['First 200 frames','Last 200 frames']):
        pos=505+616*j
        dot(pos,120,[blue,orange][j],13,j)
        text(pos+32,120,msg,37,True,anchor='lm')
    text(84,187,'Block',33,True)
    text(356,187,'Load',33,True,anchor='rm')
    x = lambda v: 425+(v+10)*16.5
    for v in range(-10,71,10):
        stroke((x(v),224,x(v),1241),line if v else label,3 if v else 5)
        text(x(v),189,str(v).replace('-','−'),34)
        text(x(v),1288,str(v).replace('-','−'),34)
    for i,row in enumerate(results['mi14']['windows']):
        y=254+i*50.5
        text(82,y,row['block'],34,True)
        text(356,y,row['load'],33,fill=label,anchor='rm')
        if i and i%4==0:stroke((22,y-25,1768,y-25),line,2)
        a,b=x(row['early']),x(row['late'])
        stroke((a,y-7,b,y+7),'#8196B3',5)
        dot(a,y-7,blue,11)
        dot(b,y+7,orange,10,1)
    save(14)

def sphere_figures():
    architecture()
    screens()
    traffic()
    for m,i in enumerate((8,9,10,12)):
        panels(m,i)
    ratio_panels()
    contrast_plot()
    windows_plot()

def character_plot():
    canvas(1248)
    header(46,'Character GPU time, DRLR minus subpasses (ms)',False)
    data=[]
    for mode,file,fields in [('fixed','contrasts.csv',('localGpu_delta','frameGpu_delta')),
                             ('switch','pairs.csv',('localGpuMs_delta','frameGpuMs_delta'))]:
        with (root/'character'/mode/file).open(encoding='utf-8-sig') as f:
            data.append([[float(row[k]) for k in fields] for row in csv.DictReader(f) if row['contrast']=='D/S'])
    if list(map(len,data))!=[12,6]:
        raise ValueError('incomplete character study')
    for i in range(2):
        top=[120,778][i]
        pen.rectangle((12,top-34,1788,top+34),fill='#EBF0F7')
        text(44,top,['Independent processes    /    12 blocks','Within-process switching    /    6 launches'][i],36,True,anchor='lm')
    for m,title in enumerate(('Materials and lighting','Whole frame')):
        centre=540+830*m
        text(centre,192,title,36,True)
        value=max(abs(row[m]) for group in data for row in group)
        scale=10**math.floor(math.log10(value/2))
        step=next(scale*t for t in [1,1.25,1.5,2,2.5,3,4,5,6,8,10] if scale*t>=value/2)
        x=lambda v:centre+v*170/step
        for t in range(-2,3):
            for y1,y2 in [(230,724),(825,1107)]:
                stroke((x(t*step),y1,x(t*step),y2),line if t else label,3 if t else 5)
            text(x(t*step),1158,f'{t*step:g}'.replace('-','−'),34,fill=label)
        for i,group in enumerate(data):
            color=[blue,orange][i]
            for j,row in enumerate(group):
                y=[250+41*j,850+46*j][i]
                if m==0:text(76,y,j+1,33,True)
                stroke((centre,y,x(row[m]),y),color,4)
                dot(x(row[m]),y,color,11,i)
    text(900,1220,'Negative differences favour DRLR. The two columns use different scales.',32,fill=label)
    save(15)

if __name__=='__main__':
    sphere_figures()
    if (root/'character/switch/pairs.csv').is_file():
        character_plot()
