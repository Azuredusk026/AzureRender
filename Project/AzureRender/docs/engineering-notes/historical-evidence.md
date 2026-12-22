# 工程选题历史证据索引

本页对应[引擎工程选题与证据](TOPIC_BACKLOG.md)的 53 处旧引用。
核验覆盖 51 个原文件路径，归档查阅状态以本页为准。
原文的技术结论和测量值保持历史记录口径。

| 状态 | 引用次数 | 原路径数 |
| --- | ---: | ---: |
| 已核验原成员 | 25 | 24 |
| 未定位原文件 | 27 | 26 |
| 仅存原清单 | 1 | 1 |

所有路径相对于引擎根目录。引用编号对应原文的链接标记。
行号对应归档的修订前原文，重复引用共用编号。
本机维护目录为 `build/maintenance/closure-20261222/engineering-history/`。其中 `mapping.json` 记录完整摘要、原目录及源索引。

## 已核验原成员

每个原成员已读取并与登记的 SHA-256 比对。
审计大包沿用已有整包摘要，本次重新核验指定成员。

| 归档编号 | ZIP 路径 |
| --- | --- |
| A1 | `build/archives/development-cleanup-20261216/acceptance.zip` |
| A2 | `build/maintenance/closure-20261222/archived-runs/b68c56.zip` |
| A3 | `build/maintenance/closure-20261222/archived-runs/c27f72.zip` |
| A4 | `build/archives/audit140/evidence.zip` |
| A5 | `build/maintenance/evidence/20261213-233456-controller-integration-dec13-e52591-692f68f4edcbf760.zip` |
| A6 | `build/archives/development-cleanup-20261216/maintenance.zip` |

| 编号及原文行 | 原文件路径 | ZIP 成员及源索引 | SHA-256 前缀 |
| --- | --- | --- | --- |
| E01（78） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/extra.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/extra.json`，源索引 `SHA256.json` | `a405629e9c027d40` |
| E02（78） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/acceptance.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/acceptance.json`，源索引 `SHA256.json` | `3aaf01604b7073ff` |
| E03（78） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/tests.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/tests.json`，源索引 `SHA256.json` | `64ff8535d9e6963e` |
| E04（78、85） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/visual.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/visual.json`，源索引 `SHA256.json` | `09b362a938c3965e` |
| E05（79） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/eye369/pair/frames/summary.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/eye369/pair/frames/summary.json`，源索引 `SHA256.json` | `2a59902ae325645d` |
| E06（82） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/route25.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/route25.json`，源索引 `SHA256.json` | `9a453f9ed7ade843` |
| E07（92） | `build/runs/20261215-130901-main-milestones-58d616/build-CoastR/visual.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-CoastR/visual.json`，源索引 `SHA256.json` | `692d8cdc9c54c068` |
| E08（93） | `build/runs/20261215-130901-main-milestones-58d616/build-Coast/visual.json` | A1 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Coast/visual.json`，源索引 `SHA256.json` | `85340d7d3789747c` |
| E09（103） | `build/runs/20261215-131029-m1-visual-regression-b68c56/M1/pixel-public-original/0-candidate/pixels.json` | A2 `files/M1/pixel-public-original/0-candidate/pixels.json`，源索引 `inventory.json` | `048becffa04dd06e` |
| E10（103） | `build/runs/20261215-131029-m1-visual-regression-b68c56/M1/pixel-benchmark-original/0-candidate/pixels.json` | A2 `files/M1/pixel-benchmark-original/0-candidate/pixels.json`，源索引 `inventory.json` | `ee95123455ef8541` |
| E11（103） | `build/runs/20261215-131029-m1-visual-regression-b68c56/M1/pair-public-original/results.json` | A2 `files/M1/pair-public-original/results.json`，源索引 `inventory.json` | `cccd0e59ef130b7e` |
| E12（122） | `build/runs/20261215-094328-ar22b-owner-c27f72/abi.json` | A3 `files/abi.json`，源索引 `inventory.json` | `9367bfb16531198e` |
| E13（122） | `build/runs/20261215-094328-ar22b-owner-c27f72/catalog-proof.json` | A3 `files/catalog-proof.json`，源索引 `inventory.json` | `fbeda0855a38c3f9` |
| E14（130） | `build/runs/20261215-081920-core33-animation-bf8f9d/report.json` | A4 `files/9b27ee7713ccf95ae7483b12ec1c5f1bb43a3b40b38aa5dbf2980704dafccfbd`，源索引 `index/85.json` 及 `original/85.json` | `9b27ee7713ccf95a` |
| E15（138） | `build/runs/20261215-063305-core32-geometry-eeda63/report.json` | A4 `files/63b25722cf91b97f1bbda1eb37fd3ebb48397d4d493933852292e4fcbaf90386`，源索引 `index/11.json` 及 `original/11.json` | `63b25722cf91b97f` |
| E16（160） | `build/runs/20261215-012852-core21-device-423190/report.json` | A4 `files/ee6708dc6b4821ec66769d4762d0ef32f0249f5b34c74c07c49df178ea473c30`，源索引 `index/52.json` 及 `original/52.json` | `ee6708dc6b4821ec` |
| E17（160） | `build/runs/20261215-012852-core21-device-423190/unit-build5/results.xml` | A4 `files/91bb6a309792b9369526f0ba845efb1da62769e448f5f029cb03a08edda56f74`，源索引 `index/52.json` 及 `original/52.json` | `91bb6a309792b936` |
| E18（173） | `build/runs/20261214-212516-performance-b24-count-d2dd5b/diagnostic.json` | A4 `files/b74b746c05e1928b108b767f639817ef0dee8e3ef9e3410726bff8d4fad9838a`，源索引 `index/56.json` 及 `original/56.json` | `b74b746c05e1928b` |
| E19（176） | `build/runs/20261214-211201-performance-b23-optin-dcf899/verification.json` | A4 `files/cc07fe0375b070b30c8c63aea42c628b14b8df453a10039ec14f7c492eea7587`，源索引 `index/98.json` 及 `original/98.json` | `cc07fe0375b070b3` |
| E20（180） | `build/runs/20261214-192132-performance-b3-warm-guard-f0357b/retake/tests/suite.json` | A4 `files/7cab6abe10ef95910e0ddba2f4f339b57ccfe7dfd29541b7a774dafd5b58a95f`，源索引 `index/12.json` 及 `original/12.json` | `7cab6abe10ef9591` |
| E21（180） | `build/runs/20261214-192132-performance-b3-warm-guard-f0357b/clean-ac-front-native.json` | A4 `files/20258e15be4880ed7a8825788362a349a33f87fd49215518e887f717d4f1e425`，源索引 `index/12.json` 及 `original/12.json` | `20258e15be4880ed` |
| E22（181） | `build/runs/20261214-192132-performance-b3-warm-guard-f0357b/clean/build.json` | A4 `files/c7b2c3c171c4f5220372b9ec962c9f45dc903c1d391bf6cb81f3fd5591d5989d`，源索引 `index/12.json` 及 `original/12.json` | `c7b2c3c171c4f522` |
| E23（182） | `build/runs/20261214-184421-performance-b21-record-3b1a8c/verification.json` | A4 `files/4da46f53a0a6769a4f47cf9c05b46956d73d298203eb774af2a9ec3b5d69767f`，源索引 `index/9.json` 及 `original/9.json` | `4da46f53a0a6769a` |
| E24（235） | `build/runs/20261213-233456-controller-integration-dec13-e52591/sunset-tile.json` | A5 `files/sunset-tile.json`，源索引 `files/.artifact-inventory.json`<br>A6 `receipts/46-20261213-233456-controller-integration-dec13-e52591-692f68f4edcbf760.zip` 内层 `files/sunset-tile.json`，源索引 `SHA256.json` | `b6bbcbed8f94468b` |

## 未定位原文件

以下文件在已核对的归档和原始索引中未定位。
原文中的技术结论和数字保留。可查的[独立旁证](#独立旁证)按各自的核验范围使用。

| 编号及原文行 | 原文件路径 | 旁证 |
| --- | --- | --- |
| U01（79） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/eye369/baseline/summary.json` | 混合精度汇总 |
| U02（81） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/materials.json` | B07 |
| U03（81、84） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/first.json` | 未定位 |
| U04（86） | `build/runs/20261215-130901-main-milestones-58d616/build-Overlay/auxiliary196.json` | 未定位 |
| U05（87） | `build/runs/20261215-130901-main-milestones-58d616/build-Refresh/proof22.json` | 未定位 |
| U06（88） | `build/runs/20261215-130901-main-milestones-58d616/build-Refresh/visual.json` | 未定位 |
| U07（89） | `build/runs/20261215-130901-main-milestones-58d616/build-Refresh/auxiliary196.json` | 未定位 |
| U08（90） | `build/runs/20261215-130901-main-milestones-58d616/build-CoastR/coverage-95.json` | 未定位 |
| U09（91） | `build/runs/20261215-130901-main-milestones-58d616/build-CoastR/projected-545.json` | 未定位 |
| U10（94） | `build/runs/20261215-130901-main-milestones-58d616/build-C49/visual.json` | 未定位 |
| U11（96） | `build/runs/20261215-130901-main-milestones-58d616/build-M4E/visual.json` | 未定位 |
| U12（100） | `build/runs/20261215-130901-main-milestones-58d616/build-M4/milestones.json` | B06 |
| U13（100） | `build/runs/20261215-130901-main-milestones-58d616/build-M4/accepted.json` | B06 |
| U14（100） | `build/runs/20261215-130901-main-milestones-58d616/build-M4/tests.json` | B06 |
| U15（100） | `build/runs/20261215-130901-main-milestones-58d616/build-M4/visual.json` | 未定位 |
| U16（101） | `build/runs/20261215-130901-main-milestones-58d616/build-M3/coast.json` | 未定位 |
| U17（101） | `build/runs/20261215-130901-main-milestones-58d616/build-M3/accepted.json` | B05 |
| U18（101） | `build/runs/20261215-130901-main-milestones-58d616/build-M3/tests.json` | B05 |
| U19（101） | `build/runs/20261215-130901-main-milestones-58d616/build-M3/visual.json` | 未定位 |
| U20（102） | `build/runs/20261215-130901-main-milestones-58d616/build-M2/ctest.json` | B03 |
| U21（102） | `build/runs/20261215-130901-main-milestones-58d616/build-M2/accepted.json` | B03 |
| U22（102） | `build/runs/20261215-130901-main-milestones-58d616/build-M2/tests.json` | B03 |
| U23（102） | `build/runs/20261215-130901-main-milestones-58d616/build-M2/visual.json` | B04 |
| U24（103） | `build/runs/20261215-130901-main-milestones-58d616/build-M1/accepted.json` | B01 |
| U25（103） | `build/runs/20261215-130901-main-milestones-58d616/build-M1/tests.json` | B01 |
| U26（103） | `build/runs/20261215-130901-main-milestones-58d616/build-M1/visual.json` | B02 |

## 仅存原清单

Core22 引用编号 I01，原文第 153 行。
原文件为 `build/runs/20261215-024048-core22-execution-98b301/report.json`。
原登记长度为 90,788 字节。

原 SHA-256 为 `c308026290483de00f0f919d836738dbff9227466d3f3e994fa97be37c3c4242`。
原清单为 `build/maintenance/sealed/20261215-024048-core22-execution-98b301-a88d8f0dd42d6ab3.json`。
精简包为 `build/maintenance/evidence/20261215-024048-core22-execution-98b301-a88d8f0dd42d6ab3.zip`。
该包内的 `files/report.json` 缺失。

故障注入及中庭帧时另有两份独立记录。
- 原路径 `build/runs/20261214-221212-p2-controller-b2c5df/ac22-visual.json`，核验副本 `build/maintenance/closure-20261222/engineering-history/sources/ac22-visual.json`。
- 原路径 `build/runs/20261214-221212-p2-controller-b2c5df/ac22-recheck.json`，核验副本 `build/maintenance/closure-20261222/engineering-history/sources/ac22-recheck.json`。

## 独立旁证

以下七项报告只覆盖各自登记的事实。
相关主仓原件保持未定位或仅存清单的状态。
完整来源与摘要见本机维护目录下的 `corroboration.json`。

### B01 原文第 103 行

独立 M1 测试任务与历史汇总的三项计数一致。保留原四批主仓验收记录的缺失状态。

对应的原文件如下。

- `build-M1/accepted.json`
- `build-M1/tests.json`

以下记录提供旁证。

- `build/maintenance/evidence/20261215-142138-m1t-1283bc-56508634ab633f39.zip`，成员 `files/M1-release/report.json`。
- `build/maintenance/evidence/20261215-142138-m1t-1283bc-56508634ab633f39.zip`，成员 `files/M1-release/tests.json`。

### B02 原文第 103 行

独立 M1 画面索引与两轮中庭帧时一致。主仓汇总原成员缺失。

对应的原文件如下。

- `build-M1/visual.json`

以下记录提供旁证。

- `build/maintenance/closure-20261222/archived-runs/b68c56.zip`，成员 `files/M1/00-index.json`。

### B03 原文第 102 行

修复后的 M2 独立测试记录覆盖 381 项单元与六项图形测试。

对应的原文件如下。

- `build-M2/ctest.json`
- `build-M2/accepted.json`
- `build-M2/tests.json`

以下记录提供旁证。

- `build/maintenance/evidence/20261215-144325-m2t-38d567-ff26c6b120fb486e.zip`，成员 `files/M2-fix/report.json`。
- `build/maintenance/evidence/20261215-144325-m2t-38d567-ff26c6b120fb486e.zip`，成员 `files/M2-fix/tests.json`。

### B04 原文第 102 行

该索引已被后续试验取代，仅供追溯，不能作为正式 M2 画面指标依据。

对应的原文件如下。

- `build-M2/visual.json`

以下记录提供旁证。

- `build/maintenance/closure-20261222/archived-runs/b68c56.zip`，成员 `files/M2/00-index.json`。

### B05 原文第 101 行

独立 M3 测试记录覆盖 384 项单元与十项图形测试。逐通道剖面与最终画面、帧时汇总仍缺失。

对应的原文件如下。

- `build-M3/accepted.json`
- `build-M3/tests.json`

以下记录提供旁证。

- `build/maintenance/evidence/20261215-152017-m3t-f79575-f4883647dae58df8.zip`，成员 `files/M3-release/report.json`。
- `build/maintenance/evidence/20261215-152017-m3t-f79575-f4883647dae58df8.zip`，成员 `files/M3-extra/report.json`。
- `build/maintenance/evidence/20261215-152017-m3t-f79575-f4883647dae58df8.zip`，成员 `files/M3-release/tests.json`。

### B06 原文第 100 行

同一 M4 版本的后续阶段检查确认注册总数、单元数和宿主切换行为。阶段检查当时仍有待测项。

对应的原文件如下。

- `build-M4/milestones.json`
- `build-M4/accepted.json`
- `build-M4/tests.json`

以下记录提供旁证。

- 原路径 `build/runs/20261215-160259-m4t-bbf40d/M4-release/through-8349.json`，核验副本 `build/maintenance/closure-20261222/engineering-history/sources/through-8349.json`。
- 原路径 `build/runs/20261215-160259-m4t-bbf40d/M4-release/sampling-8177.json`，核验副本 `build/maintenance/closure-20261222/engineering-history/sources/sampling-8177.json`。

### B07 原文第 81 行

Overlay 候选专项索引保留覆盖层缺失像素统计与四类材质复核。主仓实测原文件缺失。

对应的原文件如下。

- `build-Overlay/materials.json`

以下记录提供旁证。

- `build/maintenance/evidence/20261216-060628-ar-overlay-d345a4-2beb88f4cc4d83c9.zip`，成员 `files/00-index.json`。

### 混合精度汇总

汇总位于 A1，成员 `Projects/FYP/Project/AzureRender/build/runs/20261215-130901-main-milestones-58d616/build-Overlay/acceptance.json`。
字段 `/eye/mixedPrecisionSeparation` 的末项为 0.010484981176109853。
原混合精度对照文件未定位。

## 离线复核

原文、映射、旁证清单和四份核验副本存于同一维护目录。
由引擎根目录运行下列命令。脚本只读核验，无需展开归档。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B build/maintenance/closure-20261222/engineering-history/verify.py
```

修订前原文存为本机维护目录下的 `TOPIC_BACKLOG.original.md`。
归档身份、成员摘要及现存旁证均可离线复核。
