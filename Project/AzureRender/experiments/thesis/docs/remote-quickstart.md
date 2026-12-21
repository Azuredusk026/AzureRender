# 论文远端开发快速上手

公开检出支持复算匿名实验数据、核对数值表及重绘四幅插图。
离线核验无需 Vulkan、引擎构建、手机或角色资产。
校方材料、完整文稿和原始证据包按[材料说明](materials.md)在本地保管。

完整检出已包含复核所需文件。
稀疏检出时保留 `experiments/thesis/` 和[场景配置](../../../projects/npr-study/npr-study.json)。
角色复核从该配置校验三景的打开顺序。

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
```

修订稿公开复算覆盖 107 行数据。两组测试各有 7 项和 8 项。
[匿名测量包](../evidence/2026-12-13-manuscript/measurements.zip)保留 30 个区组的 90 次启动。
Pixel 7 的 60 次启动单独复算。角色计时和排练另列。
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
路径相对于论文根目录。最新稿还使用 12 月 16 日审阅稿。

```powershell
& $python -B "$paper/review.py" --manuscript
& $python -B "$original/trace.py" --manuscript
& $python -B "$original/trace.py" --proof
```

最新稿应通过 73 页、21 张表、14 幅图及 102 处页码跳转核验。
两版历史文稿各有 62 页，统计表均对应 30 个原始区组。
文稿核验缺少原件时会报错。

## Word 修订与 PDF 导出

按[修订稿索引](../delivery/2026-12-21-revision/README.md)定位 Word 和 PDF 的页码。
以最新稿为工作副本，编辑时保留正文、图表及域结构。
Word 导出使用 Microsoft Word 16.0 和原论文模板。
在导出前刷新目录、图表目录、页码及交叉引用域。

保留 PDF 导出中的链接和书签。
新副本需按实际正文更新统计及页码索引。
冻结稿的核验记录对应其原始文件摘要。
使用 `review.py --directory <副本路径>` 选择另一份具备对应结构的修订稿。

人工签署和正式 Turnitin 回执须由学校规定流程取得。
提交检查见[交件核对](../delivery/2026-12-13-proof/提交核对.md)。
