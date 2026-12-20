"""One paired point per block. Scales are independent across physical units."""
import argparse
import csv
from pathlib import Path
import sys

from fixed_results import PAIRS, RECORDS, verify

sys.path.insert(0,str(Path(__file__).resolve().parent.parent))
from sphere_figures import Plot,INK,NOTE,LINE,COLORS


def draw(root,out):
    report = verify(root)
    with (root/"contrasts.csv").open(encoding="utf8") as stream:
        rows = list(csv.DictReader(stream))
    g = Plot(1600,998,"Path comparison   /   Paired differences at one fixed pose",
             "RTX 4060 Laptop GPU     1920 × 1080     12 blocks     60 separate editor runs     1,000 measured frames per run")
    labels = ["Subpasses vs","DRLR vs","DRLR vs","Reference"]
    second = ["Traditional","Traditional","Subpasses","Last vs first"]
    widths = [.8,6,45]
    titles = ["Local GPU time (ms)","Whole-frame GPU time (ms)","Local CPU recording (µs)"]
    for i,(col,title,limit) in enumerate(zip(RECORDS,titles,widths)):
        x = 447+435*i
        g.text(x,166,title,24,anchor="middle",weight="bold")
        for n in (-1,0,1):
            tx = x+181*n
            g.text(tx,204,f"{n*limit:g}",18,NOTE,"middle")
        for j,code in enumerate(PAIRS):
            y = 224+158*j
            if i==0:
                g.line(46,y,1554,y,LINE if j!=3 else INK,1.4)
                g.text(48,y+62,labels[j],23,weight="bold")
                g.text(48,y+92,second[j],22)
            for n in (-1,0,1):
                tx = x+181*n
                g.line(tx,y+11,tx,y+107,NOTE if n==0 else LINE,1.2)
            group = [row for row in rows if row["contrast"]==code]
            for row in group:
                value = float(row[col+"_delta"])
                if abs(value)>limit:
                    raise ValueError("Enlarge calculation range")
                xx = x+value/limit*181
                yy = y+16+(int(row["block"])-1)*7.6
                color = COLORS[int(row["cycle"])]
                g.svg.append(f'<circle cx="{xx:.2f}" cy="{yy:.1f}" r="4.2" fill="{color}"><title>'
                             f'Block {row["block"]}   {code}   {value:+.5f}</title></circle>')
            stats = report["contrasts"][code][col]["delta"]
            precision = 2 if i==2 else 4
            g.text(x,y+137,f'Median {stats["median"]:+.{precision}f}     |     Abs. median {stats["medianAbsolute"]:.{precision}f}',
                   18,INK,"middle",weight="bold")
    g.line(46,862,1554,862,INK,1.6)
    for i,label in enumerate(["Blocks 1 to 6","Blocks 7 to 12"]):
        x = 55+205*i
        g.svg.append(f'<circle cx="{x}" cy="901" r="6.5" fill="{COLORS[i+1]}"/>')
        g.text(x+18,908,label,21)
    g.text(504,907,"Top to bottom in each panel follows block order. Negative values mean the first path took less time.",20)
    g.text(47,948,"Each point subtracts two process means. The last row compares the same traditional path at the end and start of a block.",21)
    g.text(47,980,"Abs. median is the median of the absolute paired differences. The reference measures background variation over a longer separation.",19,NOTE)
    g.save(out,"paired-differences")


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("--output",type=Path,required=True)
    options = parser.parse_args()
    options.output.mkdir(parents=True,exist_ok=False)
    draw(options.archive,options.output)
