# 双设备复测稿核对

本目录提供本地论文交件的核对工具。
实验条件见[复测说明](../../tools/remeasure/README.md)。
材料的管理范围见[课程与研究资料](../../docs/materials.md)。
以下命令从 `experiments/thesis` 运行。

完整论文共 73 页，阅读副本共 56 页。
测量包包含 458 项记录，交付根目录另附八份常用 CSV。
本地资料中的图像、原生抓帧和采集日志供作者复核。
数据说明见当期交付目录的 `data-guide.md`。

## 原始记录

使用 Python 3.11 或更高版本，依赖见[清单](../../requirements.txt)。
`FYP_RUN` 指向本次复核登记的受管任务。
解压目标使用该任务下的空闲路径。已有目录受保护。

```powershell
$paper = 'materials/final-rewrite-v4'
$review = 'delivery/2026-12-25-remeasurement'
$data = Join-Path $env:FYP_RUN 'study'
python -B "$review/verify_bundle.py" $paper --unpack $data
python -B "$review/verify_csv.py" "$data/spheres"
python -B tools/remeasure/results.py "$data/spheres"
python -B tools/remeasure/sensitivity.py "$data/spheres"
python -B tools/remeasure/audit_spheres.py "$data/spheres"
python -B tools/remeasure/audit_character.py "$data/character"
```

[包核对工具](verify_bundle.py)读取 `sha256.json`。
它逐项核对文件和归档成员，默认只读常规交件。
持有受限材料时，在首次解压命令加 `--private --images`。
此时会核对本地归档并补充图像，角色核对命令可加 `--images`。

[明细核对](verify_csv.py)读取正式尝试的逐帧数组。
它分别重算启动摘要、同一区组内的绝对差和相对变化率。
最后逐负载对照五个区组的配对中位数。
设备标签和顺序以计划及验收回执为准。

[安装包核对](verify_apk.py)仅在采集期使用。
参数依次为已签名 APK 和手机计划文件。
核对范围为实际采集程序摘要、ARM64 库清单和 ELF 加载段。
本轮清单要求安装时解压原生库。签名和 APK 对齐由 Android SDK 单独核验。
交付记录保留检查结果和摘要。

## 论文与图表

[绘图程序](../../tools/remeasure/figures.py)在 Windows 下使用 Arial 字体。
程序从原始图像、计时汇总和配对表生成十四幅插图。
[全文核对](verify.py)读取作者本地重建目录内的段落计划和表值。

```powershell
python -B tools/remeasure/figures.py $data
python -B "$review/verify.py" $paper --plan "$paper/_local/rebuild/ready" --figures "$data/art"
python -B "$paper/_local/rebuild/claims.py" $data "$paper/DMT2309242_FYP2_Thesis.docx"
python -B "$paper/_local/rebuild/walk_review.py" "$data/character" --write
python -B delivery/2026-12-21-revision/excerpt.py "$paper/DMT2309242_FYP2_Thesis.pdf" --check "$paper/FYP2_Abstract_and_Chapters_Review.pdf"
```

核对覆盖题录、文内作者与年份、交叉引用、页脚、章节书签和图表落点。
[核对副本](../2026-12-21-revision/excerpt.py)逐页比对内容流、文字位置和渲染结果。
生成阶段的 `--add-navigation` 只用于受管目录中的新导出 PDF。
工具核验书签与页码后逐页比对，并在计划目录保存原始导出。
正文数值核对使用解压后的记录。交互回放核对使用四次会话的压缩原始记录。
当 `walkthroughs.csv` 已存在时，`--write` 校验内容是否相同。缺少该文件时，工具在解压目录生成副本。
