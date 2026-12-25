"""从原始帧重算球体明细表，核对配对方向、温度、单位和重复次数。"""
from argparse import ArgumentParser
import csv
from hashlib import sha256
import json
from math import isclose
from pathlib import Path
from statistics import fmean, median, stdev, variance


def require(ok, label):
    if not ok:
        raise ValueError(label)


def read(path):
    return json.loads(path.read_bytes())


def data(path):
    with path.open(newline='', encoding='utf8') as f:
        return list(csv.DictReader(f))


def equal(a, b):
    return isclose(float(a), b, rel_tol=1e-11, abs_tol=1e-10)


def calculate(row, path):
    doc = read(path)
    times = doc['gpuMs']
    cpu = doc['cpuRecordingMs']
    require(len(times) == len(cpu) == 1000 and doc['warmup'] == 300, '帧数')
    require(doc['path'] == row['path'], '路径')
    ordered = sorted(times)
    p95 = ordered[949] + 0.05 * (ordered[950] - ordered[949])
    values = dict(gpuMeanMs=fmean(times), gpuP95Ms=p95, cpuMeanMs=fmean(cpu), gpuVarianceMs2=variance(times),
                  gpuCv=stdev(times)/fmean(times), first200Ms=fmean(times[:200]), last200Ms=fmean(times[-200:]))
    for name, v in values.items():
        require(equal(row[name], v), name)
    require(equal(row['driftPercent'], 100*(values['last200Ms']/values['first200Ms']-1)), '漂移量')
    return values


def verify(folder):
    symbols = {'traditional':'T', 'subpasses':'S', 'drlr':'D'}
    runs = data(folder/'runs.csv')
    pairs = data(folder/'pairs.csv')
    loads = data(folder/'workloads.csv')
    require((len(runs),len(pairs),len(loads)) == (120,120,24), '表长')
    groups = {}
    ids = set()
    for row in runs:
        dev, block, pos = row['device'], int(row['block']), int(row['position'])
        require(dev in ('mi14','rtx4060') and 1 <= block <= 40 and 1 <= pos <= 3, '设备或编号')
        base = folder/dev/f'block-{block:02}'
        accepted = read(base/'accepted.json')
        spec = accepted['block']
        name = spec['paths'][pos-1]
        receipt = accepted['rows'][pos-1]
        load = str(spec['width']*9//16)+'p '+spec['mesh']
        require(spec['device'] == dev and load == row['load'] and spec['repeat'] == int(row['repeat']), '负载')
        require(name == row['path'] and int(row['attempt']) == accepted['attempt'], '顺序')
        path = base/('attempt-'+str(accepted['attempt']))/(name+'.json')
        require(path.relative_to(folder).as_posix() == row['record'], '相对路径')
        require(sha256(path.read_bytes()).hexdigest() == row['sha256'] == receipt['sha256'], '原始摘要')
        require(receipt['image'] == row['imageSha256'] and receipt['pid'] == int(row['pid']), '回执')
        for key, time in [('before','startUtc'), ('after','endUtc')]:
            require(equal(row[key+'C'], receipt[key]['temp']) and row[time] == receipt[key]['utc'], '传感器')
        require(''.join(symbols[x] for x in spec['paths']) == row['order'], '次序')
        key = (dev, load, block)
        ids.add(block)
        group = groups.setdefault(key, {})
        require(symbols[name] not in group, '重复路径')
        group[symbols[name]] = calculate(row, path)
    require(ids == set(range(1,41)) and len(groups) == 40, '覆盖')
    summaries = {}
    seen = set()
    for row in pairs:
        dev, load, block, pair = row['device'], row['load'], int(row['block']), row['contrast']
        require(pair in ('S/T','D/T','D/S') and (block,pair) not in seen, '重复配对')
        seen.add((block,pair))
        peers = [r for r in runs if r['block'] == str(block)]
        require(len(peers)==3 and all(r[k] == row[k] for r in peers
                for k in ('order','repeat','load','device','attempt')), '配对标签')
        group = groups[(dev,load,block)]
        x, y = pair.split('/')
        a, b = group[x], group[y]
        out = {}
        for key in a:
            out[key+'Percent'] = 100*(a[key]/b[key]-1)
            out[key+'Delta'] = a[key]-b[key]
        require(all(equal(row[k], v) for k,v in out.items()), '配对统计量')
        summaries.setdefault((dev,load,pair), []).append(out)
    require(len(summaries) == 24, '汇总行数')
    for row in loads:
        group = summaries.pop((row['device'],row['load'],row['contrast']))
        require(len(group) == int(row['n']) == 5, '重复次数')
        for key in group[0]:
            require(equal(row[key+'Median'],median(item[key] for item in group)), '负载中位数 '+key)
    print('已核对 120 次启动、120 项区组配对、24 项负载汇总。')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    verify(parser.parse_args().folder)
