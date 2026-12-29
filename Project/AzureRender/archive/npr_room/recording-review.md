# 本机录制素材核验

[重压工具](repack_recording.py)处理已有授权的本机成片。输入应含一条视频和一条音轨。工具读取录制收据和独立的工程验收收据，在新目录中生成 `review.mp4` 与 `receipt.json`。正式入口、存档和原片由发布流程保管。

## 录制来源

两份收据采用 UTF-8 编码的 JSON 对象。摘要使用小写十六进制 SHA-256。录制收据对应最终交付的输入文件和录制时的工程，验收收据来自实机交互与动作回归。工程清单应覆盖全部变更项，包括沿用的材质及道具绑定。多段剪辑应先逐段核实同一版本，再计算合成输入的摘要。

| 字段 | 对应文件 | 所需收据 |
| --- | --- | --- |
| `sourceSHA256` | 送交重压的本机录制文件 | 录制 |
| `playerSHA256` | 实际运行的播放器 | 录制、验收 |
| `projectLockSHA256` | 工程的 `.project-lock.json` | 录制、验收 |
| `levelSHA256` | 实际载入的关卡文件 | 录制、验收 |

摘要可以验证文件一致性。素材许可、采集时间以及剪辑中每段画面的实际来源需结合采集命令和原始记录核实。

## 操作

从引擎目录运行，`$source` 指向本机录制文件，`$capture` 和 `$release` 分别为录制和验收收据，`$review` 为已取得空间预算的任务下的新目录。

```powershell
$python = 'build/reinstall-environment/venv/Scripts/python.exe'
& $python -B -m tools.npr_room.repack_recording $source $capture $release $review
```

工具使用项目虚拟环境中的 FFmpeg 对源片与输出片的第一条视频和音轨执行完整解码，并用 OpenCV 核对容器帧数、画幅与帧率。视频编码为 H.264，像素格式为 `yuv420p`，音频编码为 AAC。默认保留源片时序。帧率、帧数、分辨率或来源不一致时终止并清理暂存目录。源片及输出片的完整解码各限时 120 秒，重压限时 150 秒。

入选前核对交付规格、操作画面和声音同步。发布时留存原片、报告、入口和两套版本摘要，核实回退副本后再更新正式文件。媒体与收据留在本机。

## 回归

```powershell
& $python -B -m unittest tools.npr_room.test_publish_room tools.npr_room.test_repack_recording tools.npr_room.test_launch_room_bundle
```

[测试](test_repack_recording.py)使用临时生成的标准色条和测试音，覆盖来源错配、收据缺项、文件变更、完整解码、计数异常、失败清理及已有输出保护。

## 本机发布与回退

[发布工具](publish_room.py)按工程清单核对程序、运行库、材质和资源。
入口和媒体分别保留完整回退收据。[发布测试](test_publish_room.py)覆盖文件漂移、
中断恢复、签收校验、驱动不匹配和用户缓存保护。
从引擎目录运行下列命令。变量使用已获预算的本机路径。

```powershell
$python = 'build/reinstall-environment/venv/Scripts/python.exe'
$candidate = 'build/runs/20261214-021113-room-ui-finish-945f50'
$bundle = 'build/current/room-ui401'
$live = 'D:/Projects/FYP-coordination/FINAL_LAUNCH'
& $python -B -m tools.npr_room.publish_room check $candidate $bundle
```

`entry` 在工程与播放器获准后安装按摘要命名的并列版本。
参数依次为候选、运行包、正式目录、新回退目录、报告、工程锁和播放器摘要。
正式快捷方式沿用应用原有存档目录。
报告中的 `{shortcutSHA256}` 由工具替换为实测摘要。

`import` 使用同版收据核对源片，生成独立复核目录。
素材、采集收据和复核目录由调用方指定，复核目录须为新路径。
交付规格为 30 至 60 秒，画幅为 1280×720 或 1920×1080。

```powershell
& $python -B -m tools.npr_room.publish_room import $candidate $bundle $source $capture $review
```

`media` 使用已验收入口和同版影片，保持快捷方式摘要。
复核目录含 `review.mp4`、`capture.json`、`receipt.json` 和 `report.md`。
同步发布图片时一并提供 `frames.jpg` 与 `hud.png`。
独立的 `publish` 命令同时发布入口和影片，另核对冷开与热开性能门槛。

签收文件由实际目检结论和交付文件摘要组成。
`approved` 记录同意发布，`mediaOnly` 表示仅更新影片与配套资料。
`current` 记录现役文件的相对路径和摘要。
`stills` 对应同时入选的两张图片。

| 字段 | 核验对象 |
| --- | --- |
| `comboSHA256` | 候选的 `combo.json` |
| `captureSHA256` | 采集收据 |
| `reviewSHA256` | 编码与解码收据 |
| `movieSHA256` | 交付影片 |
| `reportSHA256` | 交付报告 |
| `launcherSHA256` | 正式运行包的 `Launch Room.cmd` |

```powershell
& $python -B -m tools.npr_room.publish_room media $candidate $bundle $live $archive $review $approval
```

回退前匹配正式目录和所有备份摘要。遇到未登记的文件变化时停止。
需要恢复完整的 6324 发布前状态时，依次回退媒体和入口。

```powershell
& $python -B -m tools.npr_room.publish_room rollback $live "$bundle/rollback-02-6324"
& $python -B -m tools.npr_room.publish_room rollback $live "$bundle/rollback-6324"
```

## 安装阶段的管线缓存

正式的 `Room.lnk` 调用 `build/current/room-ui401/Launch Room.cmd`。
启动脚本传入 `--pipeline-seed` 和独立固定的 `--pipeline-seed-sha256`。
策略文件为 `prime-6324/autoload.json`。首次启动在创建播放器进程前执行校验。
已有 `.azure/` 的工程直接使用原运行目录。

[首启接口](pipeline_seed.py)向其他本机程序包提供 `try_install`。
调用方传入策略路径、固定摘要、实际可执行文件、工程文件和着色器目录。
策略绑定了清单时，调用方同时传入 `manifest`。
返回状态为 `installed`、`existing` 或 `skipped`，第二个返回值说明原因。

```python
from tools.npr_room.pipeline_seed import try_install

status, detail = try_install(policy, pinned_digest, player, project, shaders, manifest=manifest)
```

路径均使用绝对路径的 `Path` 对象。
从本机实际加载并成功复用的缓存生成策略，将策略摘要写入受控启动命令。
策略采用 UTF-8 JSON。每个程序包独立登记以下字段。

| 字段 | 来源与校验 |
| --- | --- |
| `schemaVersion`、`file`、`sha256` | 版本 1、同目录管线文件名及完整摘要 |
| `device`、`profile` | 本机能力报告中的设备信息和启动日志中的着色器标识 |
| `playerSHA256`、`projectSHA256` | 实际运行的程序和工程入口 |
| `manifestSHA256` | 选用的安装清单摘要 |
| `projectFiles`、`runtimeFiles` | 相对路径与摘要的映射，分别以工程目录和程序所在目录的上一级为根 |
| `shaderSHA256` | 对全部 `.spv` 文件名与摘要映射调用 `shader_digest` 的结果 |

Windows 64 位启动器通过系统 Vulkan 加载器查询设备、驱动和管线缓存 UUID。
工程首次启动时还会检查运行库和全部着色器。通过后原子安装缓存副本。
策略缺失、设备不符或写入失败时，程序继续正常启动，由引擎自行构建管线。
存档始终由原有启动参数指定。

正式启动命令的回退副本位于 `build/current/room-ui401/rollback-auto-6324/`。
本机脚本 `switch.py restore` 恢复原命令，`switch.py enable` 启用自动预热。
两项操作均核验目标路径和摘要。已运行过的工程保留当前缓存。

### 独立安装检查

`prime` 面向本机全新项目目录。目标目录需含匹配的工程、资产和工程锁。
`$caps` 指向目标设备当前的能力报告，`$project` 指向独立安装目录。
工具核对设备、驱动、管线标识、缓存摘要、程序和资源。
引擎在读取时另核对当前设备的管线缓存标识与校验和。

```powershell
$seed = "$bundle/prime-6324"
$cache = (Get-ChildItem -LiteralPath $seed -Filter '*.azpc' -File).FullName
& $python -B -m tools.npr_room.publish_room prime $seed $bundle $project $cache "$seed/receipt.json" $caps
```

已有缓存目录受保护。需要撤销尚未使用的安装缓存时运行以下命令。
目标已出现运行时文件、协调锁或其他写入时，工具保留现场。

```powershell
& $python -B -m tools.npr_room.publish_room unprime $project "$seed/receipt.json"
```

## 批次 6324 的交付证据

八段同版实录使用固定步长和独立存档。开场使用正式启动路径。
其他镜头直接进入房间，采集收据记录入口、机位、按键和命令摘要。
十四处选段共 1,419 帧，音轨按回放时点混入 11 项本机素材。
开关窗段 6365 的拼接帧率异常，逐段解码重编后核实 470 帧。

正式片时长 59.125 秒，画幅 1280×720，每秒 24 帧。
交付编码与母片逐帧核对，平均每通道绝对误差为 0.331。
单声道 48 kHz 解码样本的相关系数为 0.99981。
持杯界面图与交付片从零开始计数的第 300 帧逐像素相同。

本机证据位于 `build/current/room-ui401/rollback-02-6324/evidence/`。
`published.json` 记录正式路径复验与隔离目录中的整组回退演练。
`capture.json`、`audio.json` 和各段独立收据记录实际来源。
启动性能见[正式入口与安装预热](../../docs/acceptance/player-startup-performance.md#正式入口与安装预热)。

## 批次 6626 的候选实录

候选工程锁为 `e96762066d93`，配套播放器摘要为 `fdd360fff8d0`。
6649 核对了全部 4,498 个清单输入。
录制工程、启动验证副本与候选安装目录各有 3,411 项资产。
录制使用单独的样例存档，镜头参数与按键见各段收据。

| 片段 | 实机批次 | 帧数 |
| --- | ---: | ---: |
| 启动与过渡 | 6640 | 600 |
| 桌面 | 6665 | 72 |
| 座椅 | 6651 | 324 |
| 桌面物件 | 6657 | 300 |
| 持杯 | 6644 | 130 |
| 开关窗 | 6662 | 470 |
| 昼夜切换 | 6663 | 360 |
| 界面操作 | 6646 | 576 |

6667 从八段录像选取十四个区间，混入十一项本机音频。
6670 核验了母片和候选片的全部音视频流。
两片均为 1280×720、每秒 24 帧，共 1,419 帧，时长 59.125 秒。
持杯图与候选片从零计数的第 300 帧逐像素相同。

两片的逐帧平均每通道绝对误差为 0.317。
单声道 48 kHz 音频样本的相关系数为 0.999745。
候选片摘要为 `67f86cbc73b59f40d7ac668ce5dfc70c9b615a41e4c4793818e63da2885703a3`。

本机归档位于 `build/current/room-ui401/candidate-6626/rollback/`。
`versions.json` 绑定快捷方式、影片、报告、分段抽帧图和持杯图。
`old/` 保存正式组，`new/` 保存候选组，`profile-source/` 保存用户存档快照。
`evidence/review.json` 汇总来源、解码和隔离目录内的切换与回退演练。

候选组待签收。首次自动预热和再次启动均超出 25 秒。
分段计时见[房间候选启动记录](../../docs/acceptance/player-startup-performance.md#批次-6626-的房间候选)。
