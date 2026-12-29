# 中庭交付归档与回放核验

[归档清单](evidence/2026-12-13/atrium-archive.json)记录入口、两条路线、计时和两部影片。
本次复算使用既有实机日志及原片，不含新增渲染采样。
[交互验收](atrium-neutral.md)给出定妆图、补光取样与回滚位置。

清单的 `directEvidence` 路径以 `Project/AzureRender/build/runs/` 为根。
路线摘要取本机原文件字节，跨平台核对输入时按 JSON 内容比较。
计时表的 `tableLfSha256` 采用 LF 换行。

## 入口与版本

本机根目录为 `D:/Projects/FYP-coordination/FINAL_LAUNCH/`。
`Atrium.lnk` 指向运行包内的 `neutral/Launch-Atrium.cmd`，参数为空。
运行包位于 `build/runs/20261212-164618-endfield-light-0fa177/`。
现役清单的 2,904 个文件与原版清单的 2,897 个文件均通过摘要核对。

| 用途 | 项目与场景挂载 | 实际来源 |
| --- | --- | --- |
| 交互入口 | `neutral.azureproject` 挂载 `neutral/` | `1bda4ce`，18 盏灯，辉光阈值 1.05、强度 0.095 |
| 留存成片 | `cinema.azureproject` 挂载 `cinema/` | `7e2b9ab`，17 盏灯，辉光阈值 0.8、强度 0.118 |
| 原交互基线 | `playable.azureproject` 挂载 `scene/` | `7e2b9ab` 的 780 帧交互对照 |

三个项目都通过 `stage:/playable.azurelevel` 定位关卡。
每份关卡含 109 个刚体组件。该计数来自关卡定义。
逐帧运行日志的 `rigidBodies` 列表为空，不能据此推断活动刚体数量。
15 条弹簧骨链按各帧关节的链标识去重核对。

双击快捷方式进入手动交互。启动自检只传入聚焦事件，运行 36 帧。
默认启动与自检均不自动执行下列两条路线。
`01_endfield_final_report.md` 与定妆图均匹配 [1bda4ce 的交付回执](evidence/2026-12-13/atrium-neutral.json)。
报告中的影片保留原灯光，入口和定妆图使用前后补光。

## 交互路线与计分

[交互输入](evidence/2026-12-13/atrium-interactive-route.json)保存 19 个事件。
原文件为 `build/runs/20261208-021046-atrium-perf-final-7ccbb7/route.json`。
调度记录 5870 对应 `build/runs/20261213-143135-atrium-p1-verify-de7a4f/back.py` 的 `rear-perf`。
播放器读取上述输入，固定步长为 1/60 秒，运行 780 帧，关闭逐帧图像输出。

输入帧号从 0 开始，计时与运行回执从 1 开始。
输入帧 450 按下 R，运行帧 451 的关卡版本由 2 变为 3。
相机、目标、遮挡、角色、关卡版本和动作片段均与原交互基线逐帧一致。
轨迹摘要以每帧的以下字段顺序生成。

```text
camera, target, cameraObstructed, frame, levelRevision, characters, animations[hero].clip
```

每帧的七个值组成数组，所有帧按时间顺序组成外层数组。对象按键名排序。以 Python 的 `json.dumps` 紧凑编码，计算 UTF-8 字节的 SHA-256。

[逐帧计时表](evidence/2026-12-13/atrium-frame-times.csv)保留全部 780 帧。
GPU 取 `rear-perf/timing.csv` 的 `frameMs`。
CPU 取 `rear-perf/timing.json` 的 `cpuFrame.workSamplesMs`，偏移为零。

第 301 至 780 帧共 480 个样本。各列升序排列后取第 456 个。
1080p 实测 GPU P95 为 10.29424 毫秒，CPU P95 为 6.9382 毫秒。
两项分别满足 13.81 和 8 毫秒的预算。
在引擎目录运行下列命令即可离线复算。

```powershell
$rows = Import-Csv docs/acceptance/nr/evidence/2026-12-13/atrium-frame-times.csv
$scored = @($rows | Where-Object { [int]$_.frame -ge 301 -and [int]$_.frame -le 780 })
if ($rows.Count -ne 780 -or $scored.Count -ne 480) { throw '计时样本数不符' }
foreach ($column in 'gpu_ms','cpu_work_ms') {
    $series = @($scored | ForEach-Object { [double]$_.$column } | Sort-Object)
    [pscustomobject]@{ Metric = $column; P95 = [math]::Round($series[455], 5).ToString('F5') }
}
```

## 演示路线与原片

[演示输入](../../../archive/endfield_native/atrium-showcase-route.json)与运行包的 `showcase-route.json` 逐字节一致。
运行包的 `segment.py` 将包内文件作为 `--game-actions` 参数。
15 个事件控制聚焦、按键及镜头滚轮，最后一个事件位于输入帧 280。
每段均以每秒 30 帧执行完整的 300 帧输入。

三份验证回执覆盖零起点的 0 至 101、99 至 200、198 至 299 帧。
三段的运行轨迹摘要一致，六个重叠帧的历史核验见[原成片回执](evidence/2026-12-12/atrium-material-review.json)。
原始中间帧已经清理，此次复核依据验证步骤、运行日志和成片解码。

运行帧 280 至 283 的相机遮挡标记为真，交互路线全程为假。
片段编号为 7、8、9。角色状态字段只有 `idle` 和 `walk`，动作切换以片段编号为准。

| 本机文件 | 完整解码 | 版本依据 |
| --- | --- | --- |
| `01_endfield_final.mp4` | 1920 × 1080，300 帧，10 秒 | 与 `7e2b9ab` 的回执和 `1bda4ce` 的留存摘要均一致 |
| `01_endfield_laevat_roam.mp4` | 1280 × 720，780 帧，26 秒 | 与本机漫游报告的规格一致，确切提交未由摘要锁定 |

两部影片的解码时间基均为 1/30 秒。逐帧显示时间戳连续，每帧持续一个时间单位。
影片校验使用 FFmpeg 的 `framemd5` 输出，保留逐帧摘要序列的 SHA-256。

[早期漫游记录](evidence/2026-12-06/laevat-spring-bones.json)记载的是同名 690 帧、23 秒版本。
其文件摘要与现存 26 秒影片不同。漫游片帧数与交互计时帧数相同，采集条件不同。

## 解码复核

在引擎目录运行以下命令。文件摘要对应清单中各片的 `sha256`。
取每帧最后一列的 MD5，去除首尾空白，每帧末尾加一个 LF。
按显示顺序拼接后计算 SHA-256，即得 `decodedMd5SeriesSha256`。

```powershell
$ff = Get-ChildItem build/reinstall-environment/venv/Lib/site-packages/imageio_ffmpeg/binaries/ffmpeg*.exe | Select-Object -First 1
$dir = 'D:/Projects/FYP-coordination/FINAL_LAUNCH/demos'
$index = Get-Content docs/acceptance/nr/evidence/2026-12-13/atrium-archive.json -Raw | ConvertFrom-Json
foreach ($item in $index.decodedMedia.PSObject.Properties) {
    $path = Join-Path $dir $item.Name
    $ref = $item.Value
    if ((Get-FileHash $path).Hash -ne $ref.sha256) { throw $path }
    $out = & $ff.FullName -v error -xerror -nostdin -threads 3 -i $path -map 0:v:0 -fps_mode passthrough -f framemd5 -
    if ($LASTEXITCODE) { throw $path }
    $i = 0
    $hashes = foreach ($line in $out) {
        if ($line.StartsWith('#')) { continue }
        $parts = $line.Split(',')
        if ([int]$parts[2] -ne $i -or [int]$parts[3] -ne 1) { throw $path }
        $i++
        $parts[-1].Trim()
    }
    $bytes = [Text.Encoding]::ASCII.GetBytes(($hashes -join [char]10) + [char]10)
    $hash = [Security.Cryptography.SHA256]::Create().ComputeHash($bytes)
    $hex = [BitConverter]::ToString($hash).Replace('-','')
    if ($i -ne $ref.frames -or $hex -ne $ref.decodedMd5SeriesSha256) { throw $path }
    [pscustomobject]@{ File = $item.Name; Frames = $i; Digest = $hex }
}
```
