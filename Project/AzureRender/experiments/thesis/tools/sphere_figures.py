"""Plain SVG figures built only from the retained sphere measurements."""
from html import escape
from pathlib import Path

INK, NOTE, LINE = "#14233B", "#43536A", "#D6DFEA"
COLORS = ("#3D4C64", "#215CC1", "#BF4A23")


class Plot:
    def __init__(self, w, h, title, caption):
        self.w, self.h = w,h
        self.svg = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img">',
                    f'<title>{escape(title)}</title><desc>{escape(caption)}</desc>',
                    '<rect width="100%" height="100%" fill="white"/>']
        self.text(46,59,title,38,weight="bold")
        self.text(47,96,caption,22,NOTE)
        self.line(46,122,w-46,122,INK,2)

    def text(self, x, y, label, size=20, color=INK, anchor="start", weight="normal"):
        self.svg.append(f'<text x="{x}" y="{y}" fill="{color}" font-size="{size}" text-anchor="{anchor}" '
                        f'font-family="Arial, Helvetica, sans-serif" font-weight="{weight}">{escape(str(label))}</text>')

    def line(self, x1, y1, x2, y2, color=LINE, width=1):
        self.svg.append(f'<line x1="{x1}" x2="{x2}" y1="{y1}" y2="{y2}" stroke="{color}" stroke-width="{width}"/>')

    def save(self, out, name):
        Path(out,name+".svg").write_text("\n".join(self.svg+["</svg>",""]), encoding="utf8", newline="\n")


def condition_plot(out, summary, names):
    g = Plot(1600,1000,"GPU time by device and workload",
             "Median within-block change in mean GPU time. Each block contains three independent runs on the same sphere workload.")
    g.text(47,165,"Resolution and mesh",22,weight="bold")
    g.text(336,165,"n",22,anchor="end",weight="bold")
    labels = ["Subpasses / Traditional", "DRLR / Traditional", "DRLR / Subpasses"]
    starts = [400,795,1190]
    for x,name in zip(starts,labels):
        g.text(x+139,165,name,22,anchor="middle",weight="bold")
        for v in (-25,0,25):
            px = x+(v+25)*5.5
            g.text(px,200,f"{v}%",18,NOTE,"middle")
    for i,(device,label) in enumerate(names.items()):
        top = 212+226*i
        g.line(46,top,1554,top)
        g.text(47,top+31,label,23,weight="bold")
        for left in starts:
            for d in (0,137.5,275):
                g.line(left+d,top+40,left+d,top+210, "#8594A9" if d==137.5 else LINE, 1.7 if d==137.5 else 1)
        for j,group in enumerate(summary[device]["byCondition"]):
            y = top+60+j*44
            w,h,c = group["condition"]
            g.text(47,y+7,f"{w} × {h}   {c}")
            g.text(336,y+7,len(group["blocks"]),20,NOTE,"end")
            for left,(code,item) in zip(starts,group["comparisons"].items()):
                value = item["medianPercent"]
                if abs(value)>25:
                    raise ValueError("Expand the common axis before plotting")
                color = COLORS[1 if value<0 else 2]
                mid = left+137.5
                end = mid+5.5*value
                g.line(mid,y,round(end,2),y,color,4)
                g.svg.append(f'<circle cx="{end:.2f}" cy="{y}" r="6.2" fill="{color}"><title>{code} {value:+.3f}%</title></circle>')
                g.text(left+367,y+7,f"{value:+.2f}%",20,color,"end",weight="bold")
    g.line(46,902,1554,902,INK,1.6)
    g.text(47,939,"Left of zero means the numerator took less time. All panels use the same scale. Each row reports the full set of accepted blocks.",21)
    g.text(47,973,"The two phones used separate builds, drivers and power conditions. These are descriptive medians. No interval estimate is shown.",20,NOTE)
    g.save(out,"condition-medians")


def series_plot(out, conditions, series):
    g = Plot(1600,1080,"Pixel 7 GPU time within each run",
             "All 20 sphere blocks. Each point is the mean of 50 consecutive measured frames. Lines are aligned by frame number within separate processes.")
    for i,label in enumerate(("Traditional","Subpasses","DRLR")):
        x = 48+224*i
        g.line(x,158,x+40,158,COLORS[i],4)
        g.text(x+52,165,label,21)
    g.text(1552,165,"Axes in every plot     0 to 10 ms    /    1 to 1,000 measured frames",20,NOTE,"end")
    curves = ["traditional","subpasses","drlr"]
    for i,group in enumerate(conditions):
        top = 186+197*i
        g.line(46,top,1554,top)
        width,height,mesh = group["condition"]
        g.text(47,top+75,f"{width} × {height}",21,weight="bold")
        g.text(47,top+105,mesh.capitalize()+" mesh",20,NOTE)
        if len(group["blocks"])!=5:
            raise ValueError("Expected five blocks")
        for j,num in enumerate(sorted(group["blocks"])):
            start = 244+j*267
            base = top+171
            g.text(start,top+30,f"Block {num:02d}",20,weight="bold")
            for v in [0,5,10]:
                y = base-12*v
                g.line(start,y,start+238,y,"#889BB0" if v==0 else LINE)
                if j==0:
                    g.text(start-13,y+6,v,17,NOTE,"end")
            for k,code in enumerate(curves):
                values = series[num][code]
                if len(values)!=20 or not all(0<ms<=10 for ms in values):
                    raise ValueError("Missing segment or value outside the common axis")
                pts = " ".join(f"{start+(n+.5)*238/20:.1f},{base-v*12:.2f}" for n,v in enumerate(values))
                g.svg.append(f'<polyline points="{pts}" fill="none" stroke="{COLORS[k]}" stroke-linejoin="round" '
                             f'stroke-width="3"><title>{code} / block {num}</title></polyline>')
    g.line(46,978,1554,978,INK,1.6)
    g.text(47,1016,"The first and last 200-frame windows correspond to four points at each end. Within-block order follows the frozen collection plan.",21)
    g.text(47,1050,"These are GPU timestamp differences. The curves alone cannot identify GPU clocks, temperature or memory traffic.",20,NOTE)
    g.save(out,"pixel7-series")
