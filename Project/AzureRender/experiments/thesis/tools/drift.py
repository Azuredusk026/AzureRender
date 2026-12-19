"""Draw measured GPU frame and reference time series as portable SVG."""
from pathlib import Path
import sys
from study import load, audit, checked, digest, require


def plot(source, root, output):
    data = audit(root)
    pilot = load(source/'pilot.json')
    plan = load(root/'plan.json')
    require(digest(source/'pilot.json') == plan['pilot'], 'pilot mismatch')
    refs = [r for r in data['runs'].values() if int(r['id'].split('-')[0]) in
            [i for i,b in enumerate(plan['blocks']) if b['kind']=='reference']]
    parts = ['<svg xmlns="http://www.w3.org/2000/svg" width="1120" height="900">',
             '<rect width="100%" height="100%" fill="#111827"/>',
             '<g font-family="sans-serif" font-size="16" fill="#dae6ff">']

    def line(y,title,points):
        xs,ys=zip(*points)
        low,high=min(ys),max(ys)
        parts.append(f'<text x="30" y="{y}">{title}  [{low:.5f}, {high:.5f}]</text>')
        coords=' '.join(f'{40+1040*(x-xs[0])/max(.00001,xs[-1]-xs[0]):.2f},'
                        f'{y+120-96*(v-low)/max(.00001,high-low):.2f}' for x,v in points)
        parts.append(f'<polyline points="{coords}" fill="none" stroke="#8fbaff" stroke-width="1.6"/>')
        parts.append(f'<text x="40" y="{y+142}">{xs[0]:.2f}</text>'
                     f'<text text-anchor="end" x="1080" y="{y+142}">{xs[-1]:.2f}</text>')
    for i,(name,rows,path) in enumerate([('Pilot',pilot['samples'],source),('Study',refs,root)]):
        line(32+440*i,name+' / mean GPU ms vs seconds',[(r['elapsed'],r['mean']) for r in rows])
        times=[v for r in rows for v in checked(path,r,plan['device'])['gpuMs']]
        line(180+440*i,'GPU ms vs concatenated reference frame',list(enumerate(times)))
        values=[(r['elapsed'],r['after']['clock']) for r in rows if r['after']['clock'] is not None]
        if len(values)>1:
            line(326+440*i,'GPU MHz after run vs seconds',values)
    output.write_text(''.join(parts)+'</g></svg>',encoding='utf8')


if __name__=='__main__':
    plot(*map(Path,sys.argv[1:]))
