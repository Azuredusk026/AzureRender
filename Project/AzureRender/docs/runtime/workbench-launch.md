# 渲染管线工作台本机启动

## 打开工作台

在 Windows x64 本机双击 `dist/npr-workbench/OpenWorkbench.exe`。
首次启动采用 `workbench` 布局。编辑器打开包内的研究工程副本。
窗口最大初始尺寸为 1600 × 900。较小的工作区按 16∶9 缩小。界面比例为系统缩放的 0.82 倍。
项目内的渲染目标尺寸由工程配置决定。

启动器按自身目录定位 `bin/AzureRender.exe` 和 `project/project.azureproject`。
程序从 `share/AzureRender/` 读取公开资源与着色器。
布局和生成缓存留在包内 `project/.azure/`。
导入元数据位于各资产旁，设备报告位于包内 `captures/`。
窗口和资源设置仅对本次启动生效。

答辩时双击 `dist/npr-workbench/OpenStudy.exe`。
该入口直接打开角色视口和 `NPR Study` 面板。
工作台入口可从右侧标签栏选择同一面板。
两个入口均使用包内的 clip 0 和 RDC 白色菱格背景。背景着色器叠加水平光带和渐变。
两个入口分别将布局存入 `defense-editor/study-focus` 和 `workbench-editor/study-focus`。
点击 `Study Focus` 可只保留视口和研究面板。
点击 `Render Pipeline Workbench` 可恢复完整工作台。
预览控制和项目发布入口位于 `Preview` 菜单。

本机可打开 `dist/npr-workbench/captures/study-ux-20261229/index.html`。
图解按讲解顺序排列，可切换同一镜头的补光、折痕和路径截图。
启动帧、逐像素对照和适用范围见[演示界面验收](../acceptance/workbench/study-ux-2026-12-29.md)。
白线空间、双击入口和授权评委版见[交付验收](../acceptance/workbench/study-distribution-2026-12-29.md)。

两个演示入口都启用[管线缓存分段预热](pipeline-cache-checkpoints.md)。
冷启动时允许并发准备场景和材质管线。
设备、驱动与着色器匹配时可复用已保存的缓存。
启动器从当前配置的日志读取本次运行的进度，提示角色载入和管线创建阶段。
首次启动可能需要数分钟。等待视口显示角色，准备完成后再开始讲解。
这些设置仅对包内编辑器进程生效。

工作台操作见[草稿预设](workbench-presets.md)和[动画预览](animation-workbench.md)。
整包可在本机可写目录间移动，双击运行无需 Python 或源码目录。
运行设备需具备兼容的 Vulkan 驱动。逐通道计时由面板按需启用。
本机包仅覆盖编辑器和研究工程所需资源。
两个 EXE 都是 Windows 图形启动器。保留同级的 `bin`、`share`、`project` 三个目录。
命令行回放使用 `OpenWorkbench.cmd` 或 [OpenStudy.cmd](../../projects/npr-study/OpenStudy.cmd)。
设置 `AZURE_STUDY_BASELINE=1` 后，仅后一个脚本进入论文原工程。

## 比较渲染路径

1. 在右侧 `Draft Presets` 选择 `Traditional`。底部 `Render Graph` 显示外部屏障。
2. 点选材质输出通道或资源，查看右侧详情。需要全图时点击 `Fit All`。
3. 打开 `Live Telemetry`，等待样本稳定。用 `Pin Snapshot` 固定当前条件。
4. 切换至 `Subpasses` 或 `Local Read (DRLR)`。重新收集样本后再固定。
5. 在对比表检查各通道耗时。用 `Reset to Level Defaults` 清除工作台预览。

草稿预览在当前文档内生效。`Apply to Level` 会产生可撤销的关卡编辑。
仅做比较时可以直接关闭预览。路径分组与计时范围见[工作台设计](../architecture/render-workbench.md)。

## 研究镜头与阶段

启动时直接进入 `Portrait`。点击 `Pause Anim` 后可拖动 `Pose Time`。
`Detail` 与 `Path Compare` 均从 0.700 秒定格开始。
`Reset Camera & Pose` 只恢复当前镜头的机位、播放状态和时间。
三个镜头均内置[姿态校正](../../projects/npr-study/config/expression-PortraitBalance.json)。

选择渲染阶段可退出外部诊断。切换镜头时保留阶段和所选路径。
`Local Lighting` 在着色输出和局部补光阶段可调，范围为 0 至 2。
`Inner Crease Outlines` 在法线和深度视图中禁用。
展开 `Live Timings` 后可点击 `Live Telemetry ↗` 打开计时历史。

## 许可与来源

本机包包含私有模型、动作、材质和纹理。
使用范围限于项目持有人的本机非商用研究与答辩。
请勿上传、公开发布或随论文分发整包。
授权范围见[研究工程说明](../../projects/npr-study/README.md)。

| 包内文件 | 用途 |
| --- | --- |
| `LOCAL-USE.txt` | 说明本机使用范围和许可位置。 |
| `project/inputs.json` | 记录私有输入的相对来源、目标、长度和 SHA-256。 |
| `workbench-manifest.json` | 记录工具摘要及每份交付文件的相对路径、来源、长度和 SHA-256。 |
| `share/AzureRender/runtime-build.json` | 记录构建配置与第三方声明摘要。 |
| `share/AzureRender/licenses/` | 保存安装组件提供的许可文本与来源记录。 |

## 生成独立包

在引擎根目录使用已完成的 [Release 构建](../development/build-scopes.md)。
按[产物管理](../development/artifact-retention.md)取得活动任务名，赋给 `$name`。
将 `$owner` 设为本次调度的负责人标识。
打包前确认研究工程的本机输入已就绪。
默认目标为 `dist/npr-workbench/`。目标目录已存在时停止打包。

```powershell
$run = (Resolve-Path -LiteralPath "build/runs/$name").Path
$queue = 'D:/Projects/FYP-coordination/tools/dispatch.py'
python -B projects/npr-study/verify.py --local
python -B tools/artifact_budget.py --run $run --planned-bytes 2147483648
python -B $queue run --owner $owner --task workbench-pack --run $name --kind build --estimate 120 --timeout 145 --command python -B tools/package_render_workbench.py pack --run $run
python -B tools/package_render_workbench.py verify
```

[打包工具](../../tools/cli/release/package_render_workbench.py)在任务的 `tmp/` 内组装候选包。
它在安装与复制前分别检查磁盘预算。
`RuntimeShaders` 和 `AzureNotices` 由当前构建的 CMake 安装入口提供。
工具核对编辑器及运行库、着色器、许可和项目输入后发布目录。
`bin` 中包含 VC143 CRT 和 `DirectXTex.dll` 所需的 OpenMP 运行库 `vcomp140.dll`。

打包需要 Vulkan SDK 的 `glslc.exe`、Python 的 Pillow 包和 Windows 的 .NET Framework 4.x 编译器。
工具用[启动器源文件](../../tools/StudyLauncher.cs)生成两份同内容入口，文件名决定初始工作区。
工具调用[预览配置](../../experiments/thesis/tools/npr_study/presentation_preview.py)处理副本。
它在包内写入待机动作、姿态和三景背景，编译四个背景着色器变体。
清单以 `presentation: upright-lines` 标记演示包，`background` 记录 `rdc-upright-line-space-2`。
启动时直接读取三景关卡中的动画表情和 0.85 折痕强度。
原始研究工程使用 clip 9 和 0.48 折痕强度。

工具仅复制清单指定的工程文件。原工程的缓存、偏好和草稿保留在原处。
工具拒绝链接、越界路径和不匹配的输入。
失败候选保留在受管任务中，供核对错误后处理。
冻结目录 `dist/npr-study-live/` 始终独立。

已有工作台仍在使用时，在打包命令末尾追加 `--stage-only`。
候选包生成在当前任务的 `npr-workbench/` 下。生成前确认该目录尚未创建。
该选项保留现有工作台及其工程。移动与自检使用新的候选包。

## 评委单文件版

先确认模型、纹理、动作和程序的交付授权覆盖指定评委。仅在授权范围内运行以下命令。
将 `$candidate` 指向已核验的候选包，或将其设为 `dist/npr-workbench`。

```powershell
$candidate = Join-Path $run 'npr-workbench'
python -B $queue run --owner $owner --task study-assessor --run $name --kind build --estimate 120 --timeout 145 --command python -B tools/study_launcher.py --package $candidate --run $run --reviewer-authorized
```

[打包工具](../../tools/cli/release/study_launcher.py)输出 `$run/Study.exe` 和本机验收记录 `$run/assessor-copy.json`。
只交付单个 EXE，可按课程要求改名。文件包含清单内的引擎、依赖、着色器、授权素材、许可声明与评审说明。
开发脚本、缓存、终端记录、未登记的用户文件和抓图留在本机。

双击进入研究面板。Windows x64 需具备 .NET Framework 4.5 或以上版本和兼容的 Vulkan 显卡驱动。
演示第三条路径需要设备和驱动支持 `VK_KHR_dynamic_rendering_local_read`。
程序把文件展开到 `%LOCALAPPDATA%\AzureRender\Study\<版本>\`，逐项核对 SHA-256 后启动引擎。
同一版本再次打开会校验原有内容并复用缓存。预留约 2 GB 可用空间。
发现资源变化时先关闭程序，移走并保留对应版本目录，再重新打开评委版。
启动参数 `--workbench` 进入完整工作台。`--smoke` 运行 40 帧并在对应编辑器配置目录下写入 `smoke.json`。
GPU 验收通过调度执行，先在无源码和外部运行库搜索路径的独立目录中验证首次启动，再复核缓存启动。

## 更新现有工作台

更新已有工作台时，先关闭编辑器并将受检候选放回任务的 `npr-workbench/`。
以下操作复核两份清单，保留截图、布局和未登记的项目文件。
已登记文件被外部修改时，更新停止。替换失败时工具回滚本轮写入。

```powershell
python -B $queue run --owner $owner --task workbench-refresh --run $name --kind build --estimate 90 --timeout 120 --command python -B tools/package_render_workbench.py refresh --run $run
python -B tools/package_render_workbench.py verify
```

## 移动与自检

关闭编辑器，确认任务内 `工作台 Moved` 路径空缺。
将新生成的整包移到该路径，核对移动前后的清单摘要。
自检通过共享 GPU 队列运行，证据目录须为新路径。

```powershell
$package = Join-Path $run '工作台 Moved'
$output = Join-Path $run 'workbench-launch'
python -B tools/package_render_workbench.py verify --package $package
python -B $queue run --owner $owner --task workbench-launch --run $name --kind gpu --estimate 120 --timeout 145 --command python -B tools/package_render_workbench.py launch --package $package --output $output
python -B tools/package_render_workbench.py check-launch --package $package --output $output
```

自检从包内执行 `OpenWorkbench.cmd`，只保留 Windows 系统搜索路径。
编辑器运行 32 帧，报告工作区、启动场景与通道计时。
正常退出后，工具从独立工作目录运行 `--check-resources`。
该检查按安装位置查找资源，不继承启动器的路径设置。
`launch.json` 保存启动前的清单摘要和进程返回值。
`pending-verification` 表示仍需核验。

`check-launch` 复核 `editor.log`、`resources.log` 与 `runtime.json` 的摘要。
资源报告采用 UTF-8。着色器和四项公开资源均应指向包内文件。
工具检查停靠状态、材质管线回退、资源释放、界面错误和包内文件。
检查通过后生成 `check.json`。同一证据可在原路径重复核验。

调度时限允许时，`smoke` 可在一次调用内完成这两步。

首次安装时确认正式目标空缺，将整包移回 `dist/npr-workbench/`。
已有安装按[更新现有工作台](#更新现有工作台)处理。
再次运行 `python -B tools/package_render_workbench.py verify` 核对交付文件。
显式保存的关卡内容若已变化，核验会报告文件差异。
保留编辑成果后再决定新包的位置和保留期限。

## 研究面板交互验收

在更新正式包前，对任务内的候选包执行输入回放。
使用独立配置目录，以 1600×900 窗口和 0.82 界面缩放运行。
首次启动可先执行上述自检，等待材质管线完成预热。
每次只提交一项检查。超时后先检查启动日志和回放记录。

```powershell
$candidate = Join-Path $run 'npr-workbench'
python -B $queue run --owner $owner --task study-ui --run $name --kind gpu --estimate 135 --timeout 145 --command python -B tests/python/test_editor_workbench.py --mode study --exe "$candidate/bin/AzureRender.exe" --project "$candidate/project/project.azureproject" --output "$run/study-ui" --width 1600 --height 900 --dpi 1.5 --english --timeout 132
```

`study-ui/run.json` 记录六个阶段的按钮颜色、拖动读数和变化像素数。
三条路径使用相同镜头与姿态，逐像素比较视口内的 RGB。
界面检查包括暂停、禁用态、草稿覆盖、计时、滚动范围和独立 HUD。
复测时使用新的输出目录。去掉 `--english` 可检查默认中文界面。

完成六个阶段的画面对照后，可用 `--study-layout-only` 复核另一种语言。
该选项保留镜头切换、覆盖释放、三路对照、展开计时和工作台检查。
结果中的 `studyLayoutOnly` 标记这一范围。

启动耗时见 `firstFramesSeconds`，交互耗时见 `interactionSeconds`。
尚未取得端点时，查看 `editor.log` 的场景准备时间和管线缓存命中数。
分段预热期间只统计已写入的缓存。完成绘制和正常卸载后再验收界面。

姿态检查使用 `--mode pose`，默认覆盖清单中的全部镜头。
单次预算不足时，用 `--pose-shot 3` 单独核验第三个镜头。
同次检查可重复指定该参数选择多个镜头，编号从 1 开始。
核对各次记录中的 `pose.completed`，确保覆盖同一副本的全部镜头。

## 离线规则测试

运行 `python -B tests/python/test_workbench_package.py` 可检查打包和启动核验规则。
[规则测试](../../tests/python/test_workbench_package.py)使用临时样本，无需私有素材。
Windows 的 CTest 项为 `AzureEditor.WorkbenchPackageRules`。
[独立包实机验收](../acceptance/workbench/render-workbench.md#新版独立包)使用完整研究工程。
