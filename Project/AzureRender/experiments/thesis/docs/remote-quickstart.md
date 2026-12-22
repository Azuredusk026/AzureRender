# 论文远端开发快速上手

公开检出支持复算匿名实验数据、核对数值表及重绘四幅插图。
离线核验无需 Vulkan、引擎构建、手机或角色资产。
校方材料、完整文稿和原始证据包按[材料说明](materials.md)在本地保管。

## 按章节写作

在[逐章清单](paper/六章审阅稿校订清单.md)按研究目标选择段落。
用[页码索引](../delivery/2026-12-21-revision/README.md)定位表图及答辩问题。
第 4 章的数值来源、子集和计时口径按下表核对。

| 要回答的问题 | 材料 | 核对重点 |
| --- | --- | --- |
| 原始样本如何回答 H2 | [原始区组表](../evidence/2026-12-13-manuscript/blocks.csv) | 两台设备共 30 组。设备间比较取同一区组的 D/S 比值 |
| 为什么两款手机的方向不同 | [Pixel 7 条件表](../evidence/2026-12-19-pixel7/condition-summary.csv) | 后续 20 组单独报告。匹配的 14 组属于这 20 组 |
| 角色负载中哪些成本会变 | [数值摘录](../delivery/2026-12-21-revision/review-data.json) | 表 4.13 至 4.15 区分绘制计数、局部 GPU、整帧 GPU、CPU 录制和主机呈现间隔 |
| 答辩现场如何解释显示卡顿 | [排练记录](../evidence/2026-12-20-npr-rehearsal/README.md) | 分列窗口、有效呈现间隔和缺失记录。保留排练 02 超时 |

可先在 `experiments/thesis/_local/` 编写个人草稿。
正文中的比例和配对差应同时写明参照路径、统计单位与设备。
修改结论时同步核对[答辩演示](../../../projects/npr-study/答辩演示.md)中的问答。

完整检出已包含复核所需文件。
稀疏检出时保留 `experiments/thesis/` 和[场景配置](../../../projects/npr-study/npr-study.json)。
角色复核从该配置校验三景的打开顺序。
编写答辩讲稿时还需检出 `projects/npr-study/答辩演示.md`。

## 环境

已验证 Python 3.11。在检出目录中的 `Project/AzureRender` 打开终端。
以下命令使用 Windows PowerShell。首次安装依赖时需要软件包来源。

```powershell
python -m venv experiments/thesis/_local/venv
$python = 'experiments/thesis/_local/venv/Scripts/python.exe'
& $python -m pip install -r experiments/thesis/requirements.txt
& $python -m pip check
```

在 Linux 或 macOS 使用虚拟环境中的 `bin/python`。
软件包版本由[依赖清单](../requirements.txt)记录。

## 公开数据复算

在引擎根目录执行下列命令。核验程序只读归档。
以下命令可直接在干净检出中运行。

```powershell
$paper = 'experiments/thesis/delivery/2026-12-21-revision'
$original = 'experiments/thesis/evidence/2026-12-13-manuscript'
& $python -B "$paper/review.py" --public
& $python -B "$paper/test_review.py"
& $python -B experiments/thesis/evidence/2026-12-19-pixel7/verify.py
& $python -B "$original/trace.py" --public
& $python -B "$original/test_trace.py"
& $python -B experiments/thesis/evidence/2026-12-22-schedule/resample.py
& $python -B experiments/thesis/evidence/2026-12-22-schedule/test_resample.py
```

修订稿公开复算覆盖 107 行数据。文稿、原始测量与排程分析的测试分别有 18、8 和 11 项。
运行时还核对温控重试条件、实际暂停、独立缓存容量查询，以及三轮三路径的[绘制计数](../evidence/2026-12-20-npr-counters/README.md)。
文稿测试使用内存构造的页面核对章首页、页码位置与连续编号，并逐格检查附表的 32 个概率。
[排程复算](../evidence/2026-12-22-schedule/README.md)从冻结种子重建 40 个区组，逐项核对前 30 组的 32 个设备内检验。
在相同的 Holm 校正范围下，32 项判定均保持一致。按负载等权的三项跨设备秩效应只作描述。
[匿名测量包](../evidence/2026-12-13-manuscript/measurements.zip)保留 30 个区组的 90 次启动。
Pixel 7 的 60 次启动单独复算。角色计时和排练另列。
程序逐行检查[150 条配对](../evidence/2026-12-20-review/pairs.csv)的工作负载、执行次序、绝对差、相对变化、方差、变异系数和首尾窗口。
两处正文时间差按未舍入数据计算，具体方法见[时间差与重复单位](paper/六章审阅稿校订清单.md#时间差与重复单位)。
[数值摘录](../delivery/2026-12-21-revision/review-data.json)用于交叉核对表格和摘要数字。

无参数运行 `review.py` 或 `trace.py` 时会检查对应目录的稿件。
未放入稿件时，输出 `Public data` 表示本次只验证测量和数据表。
若只放入 Word 或 PDF 之一，程序按文稿不完整报错。
显式传入 `--public` 可单独复算公开数据。

Pixel 7 的运行表和条件表可输出到独立目录。
指定输出路径时，该目录应尚未存在。

```powershell
$out = 'experiments/thesis/_local/pixel7-recomputed'
& $python -B experiments/thesis/evidence/2026-12-19-pixel7/verify.py --output $out
```

[排练证据](../evidence/2026-12-20-npr-rehearsal/README.md)包含原始压缩记录及摘要。
通过 `review.py --rehearsal <目录>` 可指定另一份完整排练归档。
核验期间沿用受检版本的摘要、单位和数值条件。

## 插图复算

最新稿的图 3.5、4.7、4.8 和 4.9 由已有统计表生成。
Windows 使用系统 Arial 字体。
其他系统可通过参数指定有合法使用权限的 Arial 字体文件。

```powershell
& $python -B "$paper/figures.py" experiments/thesis/_local/recomputed-figures
```

字体参数为 `--font-regular` 和 `--font-bold`。
两项依次指定 Arial Regular 与 Arial Bold 的 TTF 文件。
制图输出四张正式 PNG 图及四张低分辨率检查图。
像素摘要会受到字体和图形库版本影响。

## 持有原件时的文稿核验

将获授权的原始证据包放在 `delivery/2026-12-13/`。
各版 Word 与 PDF 的文件名和摘要见对应目录的 `verification.json`。
路径相对于论文根目录。12 月 21 日稿及其校订副本还使用 12 月 16 日审阅稿。

```powershell
& $python -B "$paper/review.py" --manuscript
& $python -B "$original/trace.py" --manuscript
& $python -B "$original/trace.py" --proof
```

第一条命令核验 12 月 21 日稿的 73 页、21 张表、14 幅图及 102 处页码跳转。
两版历史文稿各有 62 页，统计表均对应 30 个原始区组。
文稿核验缺少原件时会报错。

## Word 修订与 PDF 导出

按[研究问题与结果补正稿索引](paper/六章审阅稿校订清单.md#章节与图表定位)定位 Word 和 PDF 的页码。
以最新稿为工作副本，编辑时保留正文、图表及域结构。
Word 导出使用 Microsoft Word 16.0 和原论文模板。
在导出前刷新目录、图表目录、页码及交叉引用域。

保留 PDF 导出中的链接和书签。
新副本需按实际正文更新统计及页码索引。
冻结稿的核验记录对应其原始文件摘要。
使用 `review.py --directory <副本路径>` 选择另一份具备对应结构的修订稿。

持有本地校订副本时，以下命令分别检查材料摘要与文稿结构。
当前研究问题与结果补正稿共 73 页，摘要 197 词，正文统计数据 107 行。
同一组 218 个正文叙述段在 Word 16.0 中计 14,134 词，脚本按空白分词计 14,133 词。
第 3.7 节的 Mann–Whitney 在 Word 中计作两个词。
证据与推断补正稿和内容与格式补正稿按空白分词分别计 14,140 词和 14,116 词。
核验时按章检查六处首页和 65 个居中页码，核对 104 个跳转，从冻结测量计算表 A.1 的 8 行数据。
以下四份历史副本各有 72 页和 107 行统计数据。APA 校订稿正文 14,134 词，摘要 188 词。
内容补正稿正文 13,989 词。排程补正稿和作者审阅稿正文均为 14,088 词。三稿摘要均为 194 词。
作者审阅稿的[书目核查](paper/六章审阅稿校订清单.md#参考文献出版项)列出两处已确认的出版地和一处待核字段。
逐项核对以相应目录的 `verification.json` 为准。

```powershell
& $python -B experiments/thesis/materials/verify_archive.py
& $python -B experiments/thesis/materials/week10-evidence/verify.py
& $python -B "$paper/review.py" --directory experiments/thesis/materials/apa-review
& $python -B "$paper/review.py" --directory experiments/thesis/materials/content-review
& $python -B "$paper/review.py" --directory experiments/thesis/materials/schedule-review
& $python -B "$paper/review.py" --directory experiments/thesis/materials/author-review
& $python -B "$paper/review.py" --directory experiments/thesis/materials/format-review
& $python -B "$paper/review.py" --directory experiments/thesis/materials/evidence-review
& $python -B "$paper/review.py" --directory experiments/thesis/materials/decision-review
```

人工签署和正式 Turnitin 回执须由学校规定流程取得。
提交检查见[交件核对](../delivery/2026-12-13-proof/提交核对.md)。

## 摘要和六章核对副本

[范围工具](../delivery/2026-12-21-revision/excerpt.py)用于独立参考文献版的 Word 导出 PDF。
输入为本人持有的完整审阅稿。工具按页首独立标题识别摘要、目录、六章和参考文献。
摘要包含关键词，正文保留原图、原表和文内引文。目录、参考文献和附录各自留在完整稿中。

在引擎根目录沿用上文的 `$python` 和 `$paper`。下例查找本地研究问题与结果补正稿，核对已有副本。

```powershell
$local = 'experiments/thesis/materials'
$full = (Get-ChildItem -File "$local/decision-review/*.pdf").FullName
& $python -B "$paper/excerpt.py" $full --check "$local/decision-prep/FYP2_Abstract_and_Chapters_Review.pdf"
& $python -B "$local/decision-prep/verify.py"
```

改稿后，将 `$full` 指向修订版完整 PDF。选择一个尚未使用的本地输出文件名。

```powershell
& $python -B "$paper/excerpt.py" $full --output "$local/decision-prep/chapters-new.pdf"
```

创建前逐页核对内容流、字词位置、透明度组和渲染结果。目标已存在时停止，原件始终只读。
工具从摘要页脚读取小写罗马数字。第一章从 1 起计，章首页可隐藏页码。
当前稿在阅读器中显示 vi、1 至 55。摘要和六章书签分别指向副本第 1、2、7、14、27、47、53 页。
印刷页码与阅读器标签不符或书签落点错误时，核对会指出问题。
标题顺序异常、选取页面含链接或批注时，先复核源稿和导出设置。
独立检查限于来源和页面一致性。正式相似度结果和回执由学校指定系统出具。
