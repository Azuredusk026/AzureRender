# 渲染管线工作台本机启动

## 打开工作台

在 Windows x64 本机双击 `dist/npr-workbench/OpenWorkbench.cmd`。
首次启动采用 `workbench` 布局。编辑器打开包内的研究工程副本。
窗口初始尺寸为 1600 × 900。界面比例为系统缩放的 0.82 倍。
项目内的渲染目标尺寸由工程配置决定。

启动器按自身目录定位 `bin/AzureRender.exe` 和 `project/project.azureproject`。
程序从 `share/AzureRender/` 读取公开资源与着色器。
布局和生成缓存留在包内 `project/.azure/`。
导入元数据位于各资产旁，设备报告位于包内 `captures/`。
窗口和资源设置仅对本次启动生效。

答辩时双击 [OpenStudy.cmd](../../projects/npr-study/OpenStudy.cmd)。
该入口直接打开角色视口和 `NPR Study` 面板。
工作台入口可从右侧标签栏选择同一面板。
两个入口均使用包内的 clip 0 和纯灰墙地与白色弧线背景。
各自布局分别存入 `defense-editor` 和 `workbench-editor`。

两个演示入口都启用[管线缓存分段预热](pipeline-cache-checkpoints.md)。
冷启动时允许并发准备场景和材质管线。
设备、驱动与着色器匹配时可复用已保存的缓存。
首次启动请等待视口显示角色，准备完成后再开始讲解。
这些设置仅对包内编辑器进程生效。

工作台操作见[草稿预设](workbench-presets.md)和[动画预览](animation-workbench.md)。
整包可在本机可写目录间移动，双击运行无需 Python 或源码目录。
运行设备需具备兼容的 Vulkan 驱动。逐通道计时由面板按需启用。
本机包仅覆盖编辑器和研究工程所需资源。

## 比较渲染路径

1. 在右侧 `Draft Presets` 选择 `Traditional`。底部 `Render Graph` 显示外部屏障。
2. 点选材质输出通道或资源，查看右侧详情。需要全图时点击 `Fit All`。
3. 打开 `Live Telemetry`，等待样本稳定。用 `Pin Snapshot` 固定当前条件。
4. 切换至 `Subpasses` 或 `Local Read (DRLR)`。重新收集样本后再固定。
5. 在对比表检查各通道耗时。用 `Reset to Level Defaults` 清除工作台预览。

草稿预览在当前文档内生效。`Apply to Level` 会产生可撤销的关卡编辑。
仅做比较时可以直接关闭预览。路径分组与计时范围见[工作台设计](../architecture/render-workbench.md)。

## 对照角色姿态

打开右侧 `NPR Study`，在 `Scene` 选择 `Material detail`。
特写定格在 0.700 秒。三个镜头默认启用 `Portrait Balance`。
取消勾选可恢复原始姿态，也可以用撤销与重做对照同一帧。
选择 `Portrait` 后切换该项，可确认待机动作仍在播放。

每份文档独立保存本次会话的选择。演示副本默认播放 clip 0。
校正数据见[表情预设](../../projects/npr-study/config/expression-PortraitBalance.json)。
已有形态键覆盖优先。需要重新观察预设时，先在动画面板清除时间轴。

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

[打包工具](../../tools/package_render_workbench.py)在任务的 `tmp/` 内组装候选包。
它在安装与复制前分别检查磁盘预算。
`RuntimeShaders` 和 `AzureNotices` 由当前构建的 CMake 安装入口提供。
工具核对编辑器及运行库、着色器、许可和项目输入后发布目录。

打包需要 Vulkan SDK 的 `glslc.exe`。
工具调用[预览配置](../../experiments/thesis/tools/npr_study/presentation_preview.py)处理副本。
它只在包内切换动作、设置三景背景并编译四个背景着色器变体。
清单以 `presentation: upright-lines` 标记演示包。
两个入口都通过 `project/config/presentation.json` 初始化三景预览。
另行传入 `--editor-actions` 会替换这组启动操作。
原始研究工程的动作校验仍要求 clip 9。

工具仅复制清单指定的工程文件。原工程的缓存、偏好和草稿保留在原处。
工具拒绝链接、越界路径和不匹配的输入。
失败候选保留在受管任务中，供核对错误后处理。
冻结目录 `dist/npr-study-live/` 始终独立。

已有工作台仍在使用时，在打包命令末尾追加 `--stage-only`。
候选包生成在当前任务的 `npr-workbench/` 下。生成前确认该目录尚未创建。
该选项保留现有工作台及其工程。移动与自检使用新的候选包。
发布前关闭现有工作台，核对并保留用户文件，确认正式目标空缺。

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

检查完成后确认正式目标空缺，将整包移回 `dist/npr-workbench/`。
再次运行 `python -B tools/package_render_workbench.py verify` 核对交付文件。
显式保存的关卡内容若已变化，核验会报告文件差异。
保留编辑成果后再决定新包的位置和保留期限。

## 离线规则测试

运行 `python -B tools/test_workbench_package.py` 可检查打包和启动核验规则。
[规则测试](../../tools/test_workbench_package.py)使用临时样本，无需私有素材。
Windows 的 CTest 项为 `AzureEditor.WorkbenchPackageRules`。
[独立包实机验收](../acceptance/workbench/render-workbench.md#新版独立包)使用完整研究工程。
