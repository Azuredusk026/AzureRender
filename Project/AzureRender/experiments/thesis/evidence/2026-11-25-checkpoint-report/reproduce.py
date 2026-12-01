"""Recompute a bounded descriptive checkpoint report from immutable raw runs."""
import argparse
from collections import Counter, defaultdict
import gzip
import hashlib
import json
import math
from pathlib import Path
import statistics


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def describe(values):
    assert len(values) == 1000 and all(math.isfinite(x) and x >= 0 for x in values)
    mean = math.fsum(values)/len(values)
    ordered = sorted(values)
    def quantile(p):
        position = (len(values)-1)*p
        lower, upper = math.floor(position), math.ceil(position)
        return ordered[lower]+(ordered[upper]-ordered[lower])*(position-lower)
    return dict(meanMs=mean, medianMs=statistics.median(values), p95Ms=quantile(.95),
                p99Ms=quantile(.99), varianceMs2=math.fsum((x-mean)**2 for x in values)/(len(values)-1))


def main(run, output):
    expected = {'formal-plan.json':'140dfd0ced619d03b4d00ceccb9b9b67afe2961c21d8e8083e9ff98d2fa1c827',
                'formal-index.json':'189e9c8f827e9d9ebc27df52512107b32d48fb9e7b0195ffb32eea17ba934d27',
                'pause-checkpoint.json':'89b948d67aa9d872b4be50c65e90dba6ecc23e559b92538eec58c50027c9e33b'}
    assert all(sha(run/name) == digest for name,digest in expected.items())
    plan, index, pause = (json.loads((run/name).read_bytes()) for name in expected)
    assert (pause['status'],pause['completedBlocks'],pause['nextBlock']) == ('paused',30,31)
    assert len(index['accepted']) == 90 and not index['rejected']
    summary_path = run/'analysis-checkpoint-2026-11-16/checkpoint-run-summary.json'
    exported = json.loads(summary_path.read_bytes())
    assert exported['dataScope'] == 'paused-checkpoint'
    assert exported['planSha256'] == expected['formal-plan.json']
    assert exported['indexSha256'] == expected['formal-index.json']
    exported_runs = {(row['block'],row['path']):row for row in exported['runs']}
    assert len(exported_runs) == 90
    groups = defaultdict(list)
    blocks = defaultdict(dict)
    inputs = []
    environment = defaultdict(list)
    for row in index['accepted']:
        raw = gzip.decompress((run/row['raw']).read_bytes())
        assert hashlib.sha256(raw).hexdigest() == row['rawSha256']
        record = json.loads(raw)
        assert record['warmup'] == 300
        assert (record['width'],record['height'],record['complexity'],record['path']) == tuple(row[k] for k in ('width','height','complexity','path'))
        total = 1300
        assert all(record[field] == total for field in ('geometryDraws','toonDraws','contourDraws'))
        assert record['nextSubpassCalls'] == (total if row['path']=='subpasses' else 0)
        assert record['beginRenderingCalls'] == (total if row['path']=='drlr' else 0)
        assert not (record['captureEnabled'] or record['validationEnabled'] or record['presentationWorkMs'])
        assert (record['device'],record['apiVersion'],record['driverVersion']) == tuple(
            plan['devices'][row['device']][field] for field in ('deviceName','apiVersion','driverVersion'))
        gpu, cpu = describe(record['gpuMs']), describe(record['cpuRecordingMs'])
        assert min(record['gpuMs']) > 0
        prior = exported_runs[(row['block'],row['path'])]
        for label, stats in (('gpu',gpu),('cpuRecording',cpu)):
            assert all(math.isclose(value,prior[label][key],rel_tol=1e-12,abs_tol=1e-12) for key,value in stats.items())
        item = dict(row, gpu=gpu, cpu=cpu)
        groups[(row['device'],row['width'],row['height'],row['complexity'],row['path'])].append(item)
        assert row['path'] not in blocks[row['block']]
        blocks[row['block']][row['path']] = item
        for boundary in ('before','after'):
            env = row[boundary]
            assert env['supply'] == plan['devices'][row['device']]['supply']
            if row['device']=='pixel6':
                assert env['thermalStatus'] == 0
                environment[row['device']].append(env['batteryTemperatureC'])
            else:
                assert all(env['gpu'][field]=='Not Active' for field in (
                    'clocks_event_reasons.sw_thermal_slowdown','clocks_event_reasons.hw_thermal_slowdown'))
                environment[row['device']].append(float(env['gpu']['temperature.gpu']))
        inputs.append(dict(raw=row['raw'],rawSha256=row['rawSha256']))
    planned = [(block['block'],position,path) for block in plan['blocks'] for position,path in enumerate(block['paths'],1)]
    accepted = [(row['block'],row['position'],row['path']) for row in index['accepted']]
    assert accepted == planned[:90]
    assert all(set(block)=={'traditional','subpasses','drlr'} for block in blocks.values())
    assert len(groups)==24 and len(blocks)==30
    paths = ('traditional','subpasses','drlr')
    labels = dict(traditional='传统多遍',subpasses='子通道',drlr='DRLR')
    device_labels = dict(pixel6='Pixel 6',rtx4060='RTX 4060 Laptop GPU')
    lines = ['# 检查点描述结果与缺失覆盖', '',
             '本报告仅描述已接受的 90/120 次独立运行、30/40 个区组及 90,000 帧，数据范围为 `paused-checkpoint`。正式采集保持暂停，恢复入口为第 31 个区组。', '',
             '## 条件统计', '',
             '各值为独立运行统计量的中位数。方差先在每次运行的 1,000 帧上用 n − 1 分母计算，再跨运行取中位数。GPU 时间使用均值与 P95，CPU 使用录制均值。', '',
             '| 设备 | 分辨率 | 复杂度 | 路径 | 独立运行数/5 | GPU 均值 ms | GPU P95 ms | GPU 方差 ms² | CPU 均值 ms |',
             '| --- | --- | --- | --- | --- | --- | --- | --- | --- |']
    conditions = []
    for key,items in sorted(groups.items()):
        device,width,height,complexity,path = key
        stats = dict(gpuMeanMs=statistics.median(x['gpu']['meanMs'] for x in items),
                     gpuP95Ms=statistics.median(x['gpu']['p95Ms'] for x in items),
                     gpuVarianceMs2=statistics.median(x['gpu']['varianceMs2'] for x in items),
                     cpuMeanMs=statistics.median(x['cpu']['meanMs'] for x in items))
        conditions.append(dict(condition=list(key),independentRuns=len(items),missingRuns=5-len(items),**stats))
        lines.append(f'| {device_labels[device]} | {width} × {height} | {complexity} | {labels[path]} | {len(items)}/5 | '+
                     ' | '.join(f'{value:.6f}' for value in stats.values())+' |')
    lines += ['', '## 区组配对', '',
              '时间变化为同一区组的 DRLR 运行均值除以子通道运行均值，再减一并乘以 100%。负值表示 DRLR 时间较短。范围为配对观测的最小值至最大值。方差次数分别比较各局部路径与同一区组传统路径。', '',
              '| 设备 | 分辨率 | 复杂度 | 配对数 | DRLR 相对子通道中位变化 % | 配对范围 % | 子通道方差较低次数 | DRLR 方差较低次数 |',
              '| --- | --- | --- | --- | --- | --- | --- | --- |']
    pairs = []
    for device,width,height,complexity in sorted({key[:-1] for key in groups}):
        local = groups[(device,width,height,complexity,'drlr')]
        observations = [100*(x['gpu']['meanMs']/blocks[x['block']]['subpasses']['gpu']['meanMs']-1) for x in local]
        lower = {path:sum(blocks[x['block']][path]['gpu']['varianceMs2'] < blocks[x['block']]['traditional']['gpu']['varianceMs2'] for x in local) for path in paths[1:]}
        pairs.append(dict(condition=[device,width,height,complexity],n=len(local),medianPct=statistics.median(observations),
                          minPct=min(observations),maxPct=max(observations),lowerVarianceCounts=lower))
        lines.append(f'| {device_labels[device]} | {width} × {height} | {complexity} | {len(local)} | {statistics.median(observations):.3f} | {min(observations):.3f} 至 {max(observations):.3f} | {lower["subpasses"]}/{len(local)} | {lower["drlr"]}/{len(local)} |')
    missing = plan['blocks'][30:]
    assert len(missing)*3 == sum(row['missingRuns'] for row in conditions) == 30
    lines += ['', '## 覆盖与环境边界', '',
              'Pixel 6 已接受 42 次运行，RTX 4060 已接受 48 次运行。各条件已有 3 或 4 次重复，完整矩阵要求每条件 5 次。所有已接受运行的边界热状态及供电检查通过。', '',
              f'Pixel 6 运行边界的电池温度为 {min(environment["pixel6"]):.1f} 至 {max(environment["pixel6"]):.1f} °C；桌面 GPU 温度为 {min(environment["rtx4060"]):.1f} 至 {max(environment["rtx4060"]):.1f} °C。这些读数对应各次运行前后，运行内部的连续变化未由这组读数覆盖。', '',
              '| 待执行区组 | 轮次 | 设备 | 分辨率 | 复杂度 | 路径顺序 |', '| --- | --- | --- | --- | --- | --- |']
    for block in missing:
        lines.append(f'| {block["block"]} | {block["repeat"]} | {device_labels[block["device"]]} | {block["width"]} × {block["height"]} | {block["complexity"]} | '+ ' → '.join(labels[path] for path in block['paths'])+' |')
    lines += ['', '## 解释与复现', '',
              '本报告保留全部已接受观测，采用运行级描述统计及区组内配对。设备之间的重复数和完成轮次存在差异，假设 H1、H2、H3 的正式解释等待完整矩阵。附件模型为 80P 与局部复用场景 64P，硬件事务观测状态为 `hardwareMeasured=false`。', '',
              f'[冻结计划]({(run/"formal-plan.json").as_posix()}) [原始索引]({(run/"formal-index.json").as_posix()}) [暂停检查点]({(run/"pause-checkpoint.json").as_posix()})', '',
              '本目录的 `reproduce.py` 以 `--run` 指定原受管目录、`--output` 指定输出目录，生成本报告和 `verification.json`。脚本逐份核对原始摘要，独立重算 GPU 与 CPU 统计，并与已有检查点导出核对。']
    assert Counter(row['device'] for row in index['accepted']) == {'pixel6':42,'rtx4060':48}
    output.mkdir(parents=True,exist_ok=True)
    report = output/'检查点描述结果与缺失覆盖.md'
    report.write_text('\n'.join(lines)+'\n',encoding='utf-8',newline='\n')
    receipt = dict(dataScope='paused-checkpoint',acceptedRuns=90,measuredFrames=90000,nextBlock=31,
                   frozenInputs=expected,summarySha256=sha(summary_path),scriptSha256=sha(Path(__file__)),
                   reportSha256=sha(report),conditions=conditions,pairs=pairs,remainingBlocks=missing,rawInputs=inputs)
    (output/'verification.json').write_text(json.dumps(receipt,indent=2,ensure_ascii=False)+'\n',encoding='utf-8',newline='\n')
    print('Verified 90 raw runs, 24 conditions, 30 complete blocks and 30 remaining scheduled runs')


if __name__ == '__main__':
    parser=argparse.ArgumentParser(__doc__)
    parser.add_argument('--run',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    main(args.run,args.output)
