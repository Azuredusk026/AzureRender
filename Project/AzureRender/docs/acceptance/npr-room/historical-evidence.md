# 房间与海天历史证据

本页登记房间图形设置及海天历史试验的证据入口。
验收结果见对应文档。运行目录编号保留为来源标识。
本机归档位于引擎的 `build/maintenance/closure-20261222/legacy-evidence/`。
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

## 复核方法

在保存本机归档的引擎目录执行摘要核验。
完整核验覆盖 15 个 ZIP 及登记的共享源文件。

```powershell
$archive = 'build/maintenance/closure-20261222/legacy-evidence'
python -B "$archive/verify_legacy.py" --verify-linked
```

读取具体成员时，先创建独立受管目录。
以下示例提取 C4.3 的边界事件记录。
程序核验文件摘要，并输出提取后的路径。

```powershell
$reviewRun = python -B tools/artifact_cleanup.py --new-run room-evidence-review --planned-bytes 10485760
python -B "$archive/verify_legacy.py" --run 71d501 --extract-member boundary/result.json --output-run $reviewRun
```

提取文件保持原始字节和摘要。
依赖存档文件标识的完整复算使用原始存档。
缺失采集的历史数值可凭现存收据审阅。
新采集按工作流登记输入并经共享队列执行。
