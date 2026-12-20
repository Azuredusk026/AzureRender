"""按提交帧号绘制主机返回间隔。细线保留每十二帧内的最大值。"""
import argparse
from math import ceil, log2
from pathlib import Path
from statistics import median

from audit import check
from evidence import unpack
from rehearsal import ENTRY, audit

PANEL = 216
LEFT = 90
WIDTH = 956


def blocks(data):
    timing = data["report"]["framePacing"]
    frames = timing["presentReturnFrames"]
    values = timing["presentReturnIntervalsMs"]
    check(frames==list(range(2,7201)) and len(values)==7199 and min(values)>0,
          "Expected one interval for each adjacent pair")
    bins = [[] for _ in range(600)]
    for i,v in zip(frames,values,strict=True):
        bins[(i-1)//12].append(v)
    points = [(median(batch),max(batch)) for batch in bins]
    check(min(mid for mid,_ in points)>=2,"Adjust the log range for this capture")
    return points


def lane(data,summary,title,y,top):
    observed = summary["monitor"]
    state = "监测有缺口" if not observed["complete"] else "独立运行" if observed["isolated"] else "有并发"
    host = summary["host"]
    points = blocks(data)
    out = []
    def x(i):
        return LEFT+i*WIDTH/7200
    def line(v):
        return y+169-(log2(v)-1)*121/(top-1)
    out.append(f'<text x="25" y="{y+20}" class="label">{title}　{state}</text>')
    numbers = (f'P95　{host["p95Ms"]:.2f} ms　　 最大　{host["maxMs"]:.2f} ms　　 '
               f'超过 33.33 ms　{host["over33_33ms"]} 次')
    out.append(f'<text x="1046" y="{y+20}" text-anchor="end">{numbers}</text>')
    for i in range(7):
        xp = x(i*1200)
        out.append(f'<path d="M{xp:.2f},{y+48}v121" stroke="#e1e6ed"/>')
        out.append(f'<text x="{xp:.2f}" y="{y+194}" text-anchor="middle" class="tick">{i*1200}</text>')
    for value,txt in [(4,"4"),(1000/60,"16.67"),(100,"100"),(1000,"1000")]:
        if value>2**top:
            continue
        h = line(value)
        color = "#cf702e" if txt=="16.67" else "#cbd5df"
        out.append(f'<path d="M{LEFT},{h:.2f}h{WIDTH}" stroke="{color}" stroke-dasharray="5 4"/>')
        out.append(f'<text x="78" y="{h+5:.2f}" class="tick" text-anchor="end">{txt}</text>')
    path = []
    stems = {False:[],True:[]}
    for i,(mid,hi) in enumerate(points):
        xp = x(i*12+6)
        path.append(f'{xp:.2f},{line(mid):.2f}')
        stems[hi>1000/30].append(f'M{xp:.2f},{line(mid):.2f}V{line(hi):.2f}')
    for spikes,color in [(False,"#92afcd"),(True,"#c14632")]:
        if not stems[spikes]:
            continue
        out.append(f'<path d="{"".join(stems[spikes])}" fill="none" stroke="{color}" stroke-width="1.25"/>')
    out.append(f'<polyline points="{" ".join(path)}" stroke="#254b80" stroke-width="1.6" fill="none"/>')
    for a in data["actions"]:
        if a["target"].startswith("npr.path."):
            out.append(f'<path d="M{x(a["frame"]+2):.2f},{y+164}v10" stroke="#734c9f" stroke-width="2"/>')
    return out


def draw(folder):
    results = audit(folder)
    rows = []
    for label,pair in results.items():
        for name,kind in zip(ENTRY,("普通计时","呈现查询"),strict=True):
            item = unpack(folder/f"{label}-{name}.json.gz")
            rows.append((item["launch"],pair[name],f"第 {label} 批　{kind}"))
    top = max(8,ceil(log2(max(row[1]["host"]["maxMs"] for row in rows))))
    height = 158+PANEL*len(rows)
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="1080" height="{height}" viewBox="0 0 1080 {height}">',
           '<title>原生编辑器的帧间隔与路径切换</title>',
           '<desc>每幅图显示一个进程中相邻呈现返回之间的间隔，保留首尾帧。不同进程共用纵轴。</desc>',
           '<style>text{font-family:"Microsoft YaHei","Noto Sans CJK SC",sans-serif;fill:#1f3048;font-size:15px}'
           '.tick{font-size:13px;fill:#485a70}.label{font-size:18px;font-weight:600}</style>',
           '<rect width="100%" height="100%" fill="white"/>',
           '<text x="25" y="39" style="font-size:25px;font-weight:600">路径切换与主机返回间隔</text>',
           '<text x="25" y="69">1920 × 1080　每轮 7200 帧　纵轴为毫秒，对数刻度　横轴为提交帧号</text>']
    for x,color,txt in [(25,"#254b80","每 12 帧中位数"),(210,"#92afcd","组内峰值"),(365,"#c14632","峰值超过 33.33 ms"),
                        (606,"#cf702e","60 帧预算"),(769,"#734c9f","切换路径")]:
        out.append(f'<path d="M{x},96h21" stroke="{color}" stroke-width="3"/><text x="{x+29}" y="101">{txt}</text>')
    for i,(data,summary,title) in enumerate(rows):
        out.extend(lane(data,summary,title,125+PANEL*i,top))
    out.append(f'<text class="tick" x="25" y="{height-17}">每轮共 7199 个间隔，首组含 11 个。图中时间来自主机返回，屏幕输出时间另列。</text>')
    return "\n".join(out+["</svg>",""])


if __name__=="__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("archive",type=Path)
    cli.add_argument("--write",action="store_true")
    args = cli.parse_args()
    path = args.archive/"intervals.svg"
    figure = draw(args.archive)
    if args.write:
        with path.open("x",encoding="utf8",newline="\n") as dest:
            dest.write(figure)
    check(path.read_text(encoding="utf8")==figure,"Chart has changed")
    print("Verified",path.name)
