# 房间与海天历史证据

本页登记房间图形设置及海天历史试验的证据入口。
验收结果见对应文档。运行目录编号保留为来源标识。
本机归档位于引擎的 `build/maintenance/closure-20261222/`。
其中 `legacy-evidence/` 保存房间与海天的首批 15 项资料，`room-followup/` 保存[房间补充归档](#房间补充归档)的 5 项资料。
仓内正式验收摘要仍可直接阅读。

## 历史归档

每个 ZIP 以完整运行目录名命名。
成员路径由运行目录名和原相对路径组成。
`index.json` 记录 ZIP 与逐目录清单的摘要。
`references.json` 提供历史引用与成员路径的对应关系。

逐目录清单登记全部存活文件及原址缺失文件。
共享工程资产登记文件标识、摘要和保留路径。
管线缓存登记长度与摘要。归档的成员逐项核验 SHA-256。

| 证据 | 运行目录 | 归档成员相对路径 |
| --- | --- | --- |
| 第二次工作选择 | `20261125-233629-room-second-work-choice-replay-53adfa` | `matrix-a.json`、`matrix-b.json`。仓内[正式摘要](evidence/2026-11-25/second-work-choice/verification.json)与[覆盖清单](evidence/2026-11-25/second-work-choice/coverage.json)可独立阅读。 |
| C4.1 图形选项 | `20261215-114959-room-c41-parity-d6c994` | `options.json`、`audit.json` |
| C4.3 控件探针 | `20261215-120328-room-c43-gameui-71d501` | `dpi/result.json`、`boundary/result.json` |
| C4.4 跨进程存档 | `20261215-121220-room-c44-store-902d9c` | `store-c20d0b0dfc76423b93fc8f341013789e/store.json` |
| C4.7 采样矩阵 | `20261215-124937-room-c47-1a8040` | `pab9.json`、`p0fd.json`、`pc52.json` |
| C4.7 首次更新 | `20261215-125455-room-c47-7e71d0` | `pb6c.json` |
| C4.10 画质重启 | `20261215-142443-room-c410-shadow-9f4832` | `restart/receipt.json`、`reject.json`、`matrix/plan.json` |
| 海天运动近岸归因 | `20261216-055307-arch-env-refresh-motion-4e3b5c` | `report.md`、`attribution.json`、`thermal.json`、`manifest.json` |
| 海天叠加分支 | `20261216-070318-arch-env-overlay-sea-d062fe` | `summary.json`、`raw-sha256.json`、`build-proof.json`、`refresh-plan.json` |

C4.7 原始画面及捕获清单有 186 项缺失。
对应路径和已有摘要位于本机归档的 `missing-c47.json`。
海天叠加试验的登记清单中有 62 项原址缺失。
对应报告、尚存日志及收据已归档。

## 长期保留范围

下列目录保留历史资料及原始存档身份。
逐目录清单记录剩余文件和共享资产的存活路径。
部分输入与原始画面已缺失，完整复算须恢复同摘要资料。

| 运行目录 | 缺失登记 | 现存证据 |
| --- | ---: | --- |
| `20261215-143236-room-c411-matrix-186451` | 1,418 | 预检、矩阵报告及 `registered/Cloudy/visual.json`、`registered/Night/visual.json`。原始参照帧和捕获清单缺失。 |
| `20261215-195458-room-c413-reference-544abe` | 386 | `reference.json`、`baseline.json`、准备清单及场景收据。376 份工程输入和九帧采集及其清单缺失。 |
| `20261215-201320-room-c414-emission-1db544` | 416 | `emission.json`、`day.json`、准备清单及场景收据。376 份工程输入和四组九帧采集及其清单缺失。 |
| `20261216-000825-room-c411-c417-point-f98929` | 386 | `geometry.json`、`Cloudy-visible.npy`、`comparison.json`、`shot.json` 及场景报告。点光复算的原始九帧与捕获清单缺失。 |
| `20261216-002506-room-c411-c418-local-a43993` | 386 | `comparison.json`、`shot.json`、`scope.json` 及场景报告。近灯复算的原始九帧与捕获清单缺失。 |
| `20261216-081549-room-c416-c427-sync-602ec5` | 757 | `receipt.json`、`initial/proof.json`、`initial/execution.json`。逐帧图片与捕获清单缺失。 |

C4.27 的交叉复算收据另有独立归档。
其 ZIP 为 `build/archives/development-cleanup-20261216/acceptance.zip`。
成员为 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/cold427.json`。
该归档保存复算收据，原始画面仍需恢复。

## 房间补充归档

本批次的 ZIP、逐目录清单、`index.json` 和 `verify_legacy.py` 均位于 `room-followup/`。
每个 ZIP 的第一层目录采用表中完整运行目录名。下表列出该目录下的代表性成员。

| 用途 | 运行目录 | 成员相对路径 | 归档前缺失项 |
| --- | --- | --- | ---: |
| C4.11 单因素播放器 | `20261215-161825-c411-b-977d3d` | `handoff.json` | 0 |
| C4.11 复验与 C4.12 | `20261215-173947-room-c411-recheck-c412-00f908` | `handoff.json`、`receipt.json` | 686 |
| C4.27 调度 9144 | `20261216-081242-room-c416-c427-plain-6acc51` | `receipt.json`、`cold-dispatch.json`、`initial/proof.json` | 730 |
| 动画检查 | `20261212-133200-room402-animation-e9a2a7` | `animation-inputs.json`、`offline.json` | 0 |
| C3 交付检查 | `20261214-211325-room-c3-delivery-a1f89d` | `installed.json`、`official-link.json` | 0 |

前三项使用归档查阅，后两项同时保留原目录。
本批归档前已有 1,416 项登记文件缺失，路径见各自清单的 `knownMissing`。
调度 9144 的 `receipt.json` 为 55,747 字节，SHA-256 为 `441977185b0d9651d81ed9daf086976e449761acf7cd4b1c9e8c8b3a2fc8003a`。
与之配对的调度 9148 见[长期保留范围](#长期保留范围)中的 `602ec5`。

## 过渡关卡和固定画面对照

本机 `transition-archive/` 保存下列三份房间归档，另有一份中庭入口切换时的核验副本。
归档核对时现存文件的摘要均相符。房间三份清单的 `knownMissing` 共列出 3,867 个此前已缺失的路径。

| 用途 | 运行目录 | 成员相对路径 | 归档前缺失项 |
| --- | --- | --- | ---: |
| C4.25 调度 9067 与同版预热 | `20261216-070318-room-c416-c425-242fd8` | `bfirst-dispatch.json`、`handoff.json`、`wb/initial/proof.json` | 3,115 |
| C4.26 调度 9126 | `20261216-075515-room-c416-c426-fda2c2` | `cold-dispatch.json`、`receipt.json` | 376 |
| C4.26 调度 9135 | `20261216-080503-room-c416-c426-release-5e7056` | `release-dispatch.json`、`receipt.json` | 376 |

调度 9067、9126、9135 均为[空管线缓存超时](room-parity-audit.md#空项目管线缓存)。
三份调度记录和两份运行收据与 `build/archives/development-cleanup-20261216/acceptance.zip` 中的成员逐字节相同。
该包的成员前缀为 `Projects/FYP/Project/AzureRender/build/runs/`，其后接运行目录名及成员相对路径。
调度 9023 的失败收据另见该包内 `20261216-061826-room-c416-c424-ff9073/repeat-dispatch.json`。该任务原址缺失。

C4.23 的 `20261216-054624-room-c416-c423-1aa593/result.json` 也按上述前缀从验收包读取。
`transition-receipts/` 保留八份运行证明。首启 33 对、复启 21 对，记录涵盖原组和固定时钟及音乐组。
核对程序按登记的图像摘要和逐帧统计重算两组差异总数，逐帧核对进度条宽差乘以四得到的像素数。
216 张图像未在采集路径找到。历史 PNG 摘要可以两两比较，重新逐像素计算须恢复原图。

## 复核方法

在保存本机归档的引擎目录执行摘要核验。
三批核验合计覆盖 24 个 ZIP 及登记的共享源文件，最后一条命令核对固定画面对照和过渡关卡收据。

```powershell
$archive = 'build/maintenance/closure-20261222/legacy-evidence'
python -B "$archive/verify_legacy.py" --verify-linked
$room = 'build/maintenance/closure-20261222/room-followup'
python -B "$room/verify_legacy.py" --verify-linked
$transition = 'build/maintenance/closure-20261222/transition-archive'
python -B "$transition/verify_legacy.py" --verify-linked
python -B build/maintenance/closure-20261222/transition-receipts/verify.py
```

读取具体成员时，先创建独立受管目录。
以下示例分别提取 C4.3 的边界事件记录和 C4.27 的调度 9144 收据。
程序核验文件摘要，并输出提取后的路径。

```powershell
$reviewRun = python -B tools/artifact_cleanup.py --new-run room-evidence-review --planned-bytes 10485760
python -B "$archive/verify_legacy.py" --run 71d501 --extract-member boundary/result.json --output-run $reviewRun
python -B "$room/verify_legacy.py" --run 6acc51 --extract-member receipt.json --output-run $reviewRun
```

提取文件保持原始字节和摘要。
依赖存档文件标识的完整复算使用原始存档。
缺失采集的历史数值可凭现存收据审阅。
新采集按工作流登记输入并经共享队列执行。
