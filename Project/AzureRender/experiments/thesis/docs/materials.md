# 论文课程与研究资料说明

论文研究涉及课程要求、开题报告、历史写作材料与实验数据。
课程原文及个人论文材料按课程和访问权限单独提供。
本地论文目录保存授权材料。
仅具有公开分发许可的内容进入公共仓库。

## 本地材料目录

下列路径相对 `experiments/thesis`。
材料目录由论文负责人管理，内容通过受限渠道提供。

| 位置 | 内容 |
| --- | --- |
| `materials/fyp1/` | 开题报告、课程要求、演示、封面、甘特图及参考资料 |
| `materials/fyp2/` | 课程指南、报告与答辩 Rubric、日志和论文模板 |
| `materials/fyp2/thesis/` | 历史研究方案、统计方法及写作准备 |
| `materials/README.md` | 本地课程与研究材料索引 |
| `materials/manifest.json`、`materials/originals.json` | 查阅版清单、原件清单及两者对应的摘要 |
| `materials/final-rewrite-v4/` | 小米 14 应用内 Turnip 与 RTX 4060 Laptop 复测稿、摘要与六章、八份 CSV、测量数据和核对记录 |
| `materials/final-rewrite-v4/_local/` | 本地受限图像、原生抓帧、采集日志、源码快照与文档重建材料 |
| `materials/final-rewrite-v3/` | 复测稿使用的来源文档与该版本的资料 |
| `materials/decision-review/` | 12 月 22 日研究问题与结果补正稿、配对差复算、两种词数统计和逐页核验 |
| `materials/decision-review/` 下的核对材料 | 报告九项评分对照、中英文填报底稿、本人核实清单和四段修订依据 |
| `materials/decision-prep/` | 摘要与六章核对副本、17 页答辩文稿及投影 PDF、英文陈述、15 个主问题、9 个追问和双面排练表 |
| `materials/evidence-review/` 与 `materials/submission-prep/` | 证据与推断补正稿、8 处修订依据和该版交件材料 |
| `materials/format-review/` | 73 页内容与格式补正稿、正文修订、分节页码、排程附表和逐页核验 |
| `materials/author-review/` | 72 页作者审阅稿、两处出版地补正、全部题录和逐页核验 |
| `materials/schedule-review/` | 72 页排程补正稿、11 处正文修订、统计及逐页复核 |
| `materials/content-review/` | 72 页内容补正稿、逐项修订、逐帧复算和 Word 导出版面核验 |
| `materials/apa-review/`、`materials/apa-audit.md` | 72 页 APA 第六版校订副本、改动与分页核验 |
| `materials/reference-audit/` | 33 个外链的核查记录、学术题录和卷级馆藏字段摘录 |
| `materials/publisher-locations.md` | 会议论文集与技术报告的出版信息及待查字段 |
| `materials/local-logbook/` | 逐周来源、初版及 `review-20261222/` 下的 16 页未签字更新稿 |
| `materials/week10-evidence/` | 第 10 周的 6 份原件、统计表与图像读回核验清单 |
| `materials/defence-rehearsal/` | 前次 17 页答辩文稿、投影 PDF 及核验记录 |
| `materials/defence-review/` | 前次答辩文稿及对应作者稿和排程补正稿的核验记录 |
| `delivery/2026-12-25-remeasurement/` | 双设备复测交付与数据核对工具 |
| `delivery/2026-12-21-revision/` | 73 页六章修订稿与公开数据复算工具 |
| `delivery/2026-12-16-review/` | 最近基准审阅稿 |
| `delivery/2026-12-13-manuscript/` | 原 62 页成稿 |
| `delivery/2026-12-13-proof/` | 原 62 页校样 |
| `delivery/2026-12-13/` | 原始实验输入证据包 |

各版使用各自目录内的同名 Word 和 PDF 文件。
[双设备复测稿核对步骤](../delivery/2026-12-25-remeasurement/README.md)使用当期本地材料。
本期图像和记录仅在授权范围内核对。论文、测量数据、个人材料与原生抓帧由作者在本地保管。
公开检出可直接核对[排程敏感性分析](../evidence/2026-12-22-schedule/README.md)的全部 32 项检验。
完整复核使用各次已有的核验记录及原始实验输入。
[远端开发快速上手](remote-quickstart.md)列出核验步骤。

持有本地资料时，在论文目录运行 `python -B materials/verify_archive.py`。
核验覆盖 34 份原件及其查阅版。
12 份材料直接使用原件，另 22 份提供独立的查阅版。
内容相同的文件可共用同一份副本。

第 10 周另有六章初稿、统计及图像核验记录共 6 份原件。
运行 `python -B materials/week10-evidence/verify.py` 可核对这批原件、交件包中的 11 张历史统计表及 6 份读回收据。
两批合计 40 份原件。日志所列日期为可查记录时点，实际参与、会议和工时由相关人员据实确认。

持有本地材料时，运行 `python -B materials/decision-prep/verify.py`。
该检查将 56 页核对副本与完整论文逐页对照，并复核答辩引用和 21 个排练填写栏。
改稿后使用[范围核对步骤](remote-quickstart.md#摘要和六章核对副本)重新选取新版本的页码。

私人通信、联系方式、签名及学校受限资料由材料负责人保管。
本地材料索引与文件清单随授权资料提供。
