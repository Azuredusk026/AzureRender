# 两台手机的 Perfetto 复核

本流程只诊断原球体负载。原始归档、编辑器角色负载与本次诊断分别保存。
首次复核选 [Pixel 7 第 32 组](../../evidence/2026-12-20-review/README.md)。
这一组的首尾相对次序发生翻转。选择依据来自既有结果，复核用于排查机制。
三次诊断不足以估计设备平均性能，也不续写 11 月中止的正式采集。

## 输入与设备

复用本机保存的 Pixel 6 可执行文件、原生资格检查器和七份共同 SPIR-V。
[输入记录](../../evidence/2026-11-25-checkpoint-report/resume-inputs.json)指定本机旧构建目录。
[程序](phone_trace.py)同时核对两个冻结清单及旧资格摘要。
在 Pixel 7 上改用共同程序会改变它原有的二进制条件。原批次仍以原清单为准。

| 条件 | Pixel 6 | Pixel 7 |
| --- | --- | --- |
| 系统构建 | CP2A.260705.006 | CP3A.261005.002.A1 |
| GPU | Mali-G78 | Mali-G710 |
| API 版本字段 | 4210993 | 4211031 |
| 驱动字段 | 226500608 | 226504704 |
| 供电报告 | AC | USB |
| Android 热状态 | 每次前后为 0 | 每次前后为 0 |

设备须有明确授权的 ADB 连接。脚本只操作指定的序列号。
系统更新或驱动变更时停止旧配置的诊断。另立清单并重做资格、图像与命令检查。
边界电池温度另记，保留不同供电方式这一限制。
原设备供电不能与 ADB 连接并存时，应恢复原调试条件或另立供电方案。

## 采集

在引擎根目录准备独立受管目录 `$r` 和本机 Trace Processor v60。
目录至少预留 160 MiB。用 [Perfetto 命令行](https://perfetto.dev/docs/reference/perfetto-cli)等待数据源启动。
每个进程各有一份 30 秒的[配置](phone.pbtxt)，使用 32 MiB 缓冲区。
分别运行子通道、DRLR、传统路径。每次 1920 × 1080、低网格、300 帧预热及 1000 帧测量。
系统追踪会影响时序。各批的时间数据始终标为诊断。
正式测量应另行平衡顺序，在该进程外关闭系统追踪和抓帧。

```powershell
$tool = 'experiments/thesis/tools/phone_trace/phone_trace.py'
python -B $tool inspect
adb devices -l
```

用本次授权的 `$serial`、`$device` 和 `$processor` 调用。设备参数取 `pixel6` 或 `pixel7`。
请先在设备上结束无关敏感操作。Perfetto 会记录全机的进程与调度元数据。
原始轨迹和调度表保留在本机，分享前需单独审核。命令会向新建的随机目录上传程序与着色器。
成功复制并核对摘要后清理本次创建的设备文件。失败时查看 `session.json` 及各路径的 `request.json`。

```powershell
$run = Split-Path $r -Leaf
python -B tools/shared_resources.py run --owner npr-study --task "trace-$device" --run $run --timeout 600 --command python -B $tool capture --device $device --serial $serial --processor $processor --output "$r/$device"
```

## 判断证据是否充分

1. 核对三次 `run.json` 的路径、设备、驱动、调用次数、帧数及图像指纹。确认采集前后的热状态和供电有效。
2. 查看各目录 `process.json` 的进程号与用时。核对 `trace.pftrace` 覆盖完整运行，检查 `quality.json` 的丢包、缓冲溢出和解析错误。发现缺失时保留诊断原件并单列重跑。
3. 用[查询](process.sql)按进程和线程筛选[调度片段](https://perfetto.dev/docs/data-sources/cpu-scheduling)，核对起止、迁核与运行间隙。线程未调度的区间还可能包含主动等待。
4. 检查设备可用的[处理器频率](https://perfetto.dev/docs/data-sources/cpu-freq)和 [GPU 频率事件](https://perfetto.dev/docs/data-sources/gpu)。记录单位、轨道名与是否缺项。没有频率事件时保留未知。
5. 系统计数器为全机数据。轨迹按基准进程首末调度片段取窗口。原程序只保留每帧 GPU 时间差，没有逐帧系统时钟戳。只能提出时段解释，不能把单帧变化归因到一个频率事件。
6. 要给出外存读写量，需另有可信硬件事务计数。频率、调度、RenderDoc 帧内容及附件估算各有独立的证据边界。

重新分析已有文件时，从 `process.json` 读取本次 PID。输出文件取新的路径。

```powershell
$d = "$r/$device/drlr"
$proc = Get-Content "$d/process.json" -Raw | ConvertFrom-Json
python -B $tool analyze --trace "$d/trace.pftrace" --pid $proc.pid --processor $processor --output "$r/drlr-check.csv"
```

## 2026 年 12 月 20 日离线验收

本机已按原清单核对九项构建输入。两台旧资格报告和第 32 组的三个实际进程通过检查。
Perfetto Python 0.60.0 的消息定义已解析配置。Trace Processor v60.0 已执行查询。
空轨迹返回目标不可见、零调度片段、无 GPU 频率事件。
设置 `AZURE_PERFETTO_PROCESSOR` 指向本机程序并提供对应 Python 包后运行[四项测试](test_phone.py)。

```powershell
$env:AZURE_PERFETTO_PROCESSOR = $processor
python -B experiments/thesis/tools/phone_trace/test_phone.py -v
```

ADB 当前没有授权设备。设备端命令和轨迹尚未验收。
本次未新增手机性能数字，保留两台手机的相对表现与机制待复核。
