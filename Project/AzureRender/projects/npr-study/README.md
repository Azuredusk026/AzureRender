# 多遍 NPR 角色研究

工程清单通过 `plugins` 启用 `npr-study`。当前编辑器需包含 `AzureNprStudyEditor`。

首次使用请看[演示与人工验收手册](演示与人工验收.md)，按图检查三条路径、计时与草稿参数。

本工程供非商用答辩使用。在引擎目录双击 `dist/npr-workbench/OpenStudy.exe` 进入角色演示。
在已打开的编辑器中，也可选择 [project.azureproject](project.azureproject)。
[答辩演示](答辩演示.md)按 15 分钟陈述、10 分钟实机操作与 15 分钟问答组织。
进入工程后角色自动待机。保持编辑模式即可操作右侧的 NPR Study 面板。

## 预览姿态

演示副本使用正直待机动作 clip 0 和 [RDC 白线空间](../../docs/acceptance/demo-upright-line-space-2026-12-27.md)。
白色菱格和水平光带由背景着色器绘制，粉蓝渐变与角色材质分开处理。
启动后直接展示角色与 `NPR Study` 控件。
使用渲染工作台时，双击独立包的 `dist/npr-workbench/OpenWorkbench.exe`。
两个入口共用演示资源，各自保存布局。

[OpenStudy.cmd](OpenStudy.cmd) 供命令行回放和原工程复验。它优先选择本机工作台中的答辩副本。
原工程保留 clip 9。设置环境变量 `AZURE_STUDY_BASELINE=1` 后运行该脚本可打开原工程。
演示读数仅用于现场说明，正式计时按原实验清单复验。
三个镜头的校正姿态随演示关卡加载。角色保留原待机时间。
姿态预设调整头部角度、嘴角高度和上眼睑轮廓。
测量范围与三机位实测见[待机与表情预览](../../docs/acceptance/workbench/portrait-balance.md)。

## 三个镜头

点击顶部 `Study Focus` 可恢复研究布局。右侧 `Shot` 提供三个镜头。

| 镜头 | 文件 | 现场操作 |
| --- | --- | --- |
| Portrait | [01-portrait](assets/01-portrait.azurelevel) | 观察脸部阴影和发丝高光。用 `Pause Anim` 定格，拖动 `Pose Time`，再按 `Play Anim`。 |
| Detail | [02-details](assets/02-details.azurelevel) | 特写固定在 0.700 秒。切换 `Render Stage View` 查看材质、补光、法线、深度和折痕。 |
| Path Compare | [03-paths](assets/03-paths.azurelevel) | 保持 `Shaded Output` 和定格姿势，依次选择三条 Vulkan 路径。 |

`Reset Camera & Pose` 恢复当前场景的机位、播放状态和起始时间。
切换镜头保留所选路径、观察阶段、折痕、补光和工具栏设置。
各文档的草稿预览独立生效。`Release Override` 可单独解除路径覆盖。
选择任一观察阶段或点击 `Reset` 可清除视口诊断和后处理截面。

## 阶段控制

- `Local Lighting` 在 `Shaded Output` 和 `Pass 2: Local Lighting` 中生效。
  0 关闭补光，1 为基准，2 放大补光增量。路径比较前恢复 1。
- `Inner Crease Outlines` 控制内部折痕。法线与深度视图禁用此项。
  在 `Crease Mask` 中关闭后只显示遮罩背景。
- `Hide Viewport Toolbar` 控制视口编辑工具。渲染图的 `HUD` 可独立开启。
- 点击 `Render Pipeline Workbench` 打开工作台。通过窗口菜单可找回研究面板。
  预览和发布命令位于 `Preview` 菜单。

比较路径时保持姿态、相机、描边和光照不变。
观察脸部、头发和衣领的最终颜色。路径和描边同时变化的帧不用于单因素比较。

## 读数

展开 `Live Timings` 查看最近至多 180 帧的中位数和第 95 百分位。
悬停在指标名上可查看范围。点击 `Live Telemetry ↗` 查看工作台计时历史。

| 面板项 | 观察范围 |
| --- | --- |
| GPU Frame | 从帧命令起点到编辑器界面绘制结束，含阴影、不透明快照和后处理 |
| GPU Local (P1+P2) | 角色主绘制与同像素补光的 GPU 时间戳差 |
| CPU Record (local) | 上述局部命令的 CPU 录制时间 |
| Last switch | 从选择路径到新路径首帧回收的时间，未计显示延迟 |

启动器通过 `--gpu-timing` 开启整帧计时。缺少结果时显示双短横线。
切换场景、图层或路径后，面板等待新条件下的在途帧回收。
三个镜头内部渲染尺寸固定为 1920 × 1080。
答辩副本采用 1600 × 900 窗口和英文界面。

原工程入口按当前主屏工作区和 DPI 选择窗口与界面比例。
项目使用垂直同步，宿主帧率上限为 120。现场流畅度目标为每秒 60 帧。
设备缺少局部读取支持时，面板会禁用 DRLR。

## 本机资源

本机已准备莱万汀、待机动作和角色材质。展示范围按项目持有人的非商用说明执行。
Git 保存关卡和 [输入清单](inputs.json)。原模型、纹理和抓帧文件均留在本机。
取得面向评委的资源授权后，可按[工作台打包说明](../../docs/runtime/workbench-launch.md#评委单文件版)生成单文件 EXE。
该文件仅供获授权的评委验收，公开分发须另行核对许可。

在引擎根目录运行以下命令可恢复本机副本并校验散列。

```powershell
python -B projects/npr-study/prepare.py
python -B projects/npr-study/verify.py --local
```

恢复脚本在 `assets_private/atrium-joint-production` 查找已有文件。
可用 `--source` 指向另一个已获授权的目录。
目标文件已存在时逐项验证，内容冲突时保留原件并报错。
缺少资源的检出可执行 `python -B projects/npr-study/verify.py` 检查场景结构。

指定原工程或未安装工作台包时，启动脚本依次查找以下编辑器。

1. `dist/npr-study-live/AzureRender.exe` 为本机[答辩版](../../experiments/thesis/evidence/2026-12-20-npr-live/README.md)。
2. `dist/npr-study-editor/AzureRender.exe` 为固定机位实验使用的冻结版本。
3. `build/ninja-msvc-release/AzureRender.exe` 为当前 Release 构建。

三处共用同一项目。正式复验用对应归档指定的二进制。
启动脚本为当前进程隔离隐式 Vulkan 层和偏好目录。
角色缓存及布局位于本机。驱动或着色器变化后请提前启动一次，等待管线创建完成。

## 复核

[项目清单](npr-study.json) 定义镜头顺序、角色节点、镜头、动作片段和分辨率。
版本 1 清单可选 `editorChrome`，默认值为 `standard`。
`study` 模式在编辑时显示精简工具栏。
`preservePathAcrossScenes` 和 `posePreset.showToggle` 默认关闭。
前者保留跨镜头设置，后者显示可选姿态预览控件。

启用预加载后，各关卡从启动时已发布的项目资源索引取得快照。
每份文档独立保存编辑状态、选择和撤销记录。
兼容文档切换时复用材质管线，资源或渲染设置不兼容时走完整装载。

[角色管线](../../experiments/thesis/docs/character-paths.md)说明三种读取实现和观察边界。
[论文修订方案](../../experiments/thesis/docs/paper/答辩与论文修订方案.md)列出历史结果与待验证假设。
[启动器与控件回放](../../experiments/thesis/evidence/2026-12-20-npr-launch/README.md)列出 378 次控件点击和各窗口布局。
[答辩窗口复核](../../experiments/thesis/evidence/2026-12-20-npr-pacing/README.md)记录上限选择与有效输出间隔。
[本机验收记录](../../experiments/thesis/evidence/2026-12-20-npr-editor/README.md)提供实测间隔、长帧和图像对照。
本机 `.azure/review/Live` 保存三个镜头、各观察视图和展开读数的 Measurements.png，仅供非商用预演。
