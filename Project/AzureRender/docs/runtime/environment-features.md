# 环境特性

## 组件选择

视图按关卡中 `renderSettings.featureIds` 的配置装配渲染特性。
每帧准备时，各特性按场景快照的节点顺序查找组件。
同一类型有多个组件时，首个启用的组件提供本帧参数。
已挂载的同类组件全部停用时，对应特性停用。

| 渲染特性 | 组件类型 | 缺少组件或场景快照时的行为 |
| --- | --- | --- |
| `environment.atmosphere` | `azure.atmosphere` | 大气停用 |
| `environment.fft-ocean` | `azure.ocean-surface` | 使用默认海面 |
| `environment.volumetric-clouds` | `azure.volumetric-cloud` | 使用默认云层 |
| `environment.water-medium` | `azure.water-medium` | 介质停用 |
| `environment.granular-surface` | `azure.granular-surface` | [颗粒地表](granular-surface.md)停用 |

大气组件的 `enabled` 默认为 `false`。
关卡需挂载该组件并将 `data.enabled` 设为 `true`。
启用后，大气特性在计算预处理阶段发布太阳光。
天空阶段生成光照查找表，供海面和云层采样。
移除组件后，下一帧停止发布太阳光和大气光照。

## 水体介质

[观测站关卡](../../projects/OceanCloudsMesh/assets/underwater.azurelevel)在海面所在节点挂载 `azure.water-medium`。
将 `environment.water-medium` 加入关卡的 `featureIds`。
组件版本为 1，`enabled` 默认开启。组件缺失或停用时保留普通海面通道。
水上启动关卡使用普通海面。

| 字段 | 单位和取值 |
| --- | --- |
| `boundedByOcean` | 默认开启。要求同节点的海面处于选中状态并提供当帧波场。关闭时介质充满视图，适合独立雾室 |
| `absorptionPerMeter`、`scatteringPerMeter` | 红、绿、蓝三通道，单位为每米，范围 0 至 10。两者之和是灭光系数 |
| `ambientRadiance` | 环境入射辐亮度，三通道分别为 0 至 20 |
| `refractiveIndex` | 对空气的折射率，范围 1 至 2，默认 1.333 |
| `windowSlopeScale` | 水下折射窗的波面斜率倍率，范围 0 至 1，默认 1。较小值便于在仰视镜头中辨认窗口边界，水线附近保留局部波面起伏 |
| `maxDistanceMeters` | 沿视线积分的距离上限，0.1 至 10,000 米 |
| `heightFalloff`、`referenceHeightMeters` | 前者为每米指数衰减率，范围 0 至 5。后者为相对密度等于 1 时的世界高度 |
| `volumeCenter`、`volumeRadii`、`volumeDensity` | 悬沙椭球的世界坐标、三个正半轴及额外密度倍率。倍率为零时关闭 |
| `sunScatter`、`spotScatter` | 太阳与聚光灯体积散射倍率，范围 0 至 20。默认各为 1，零值关闭对应光源的体积项 |
| `sunAnisotropy`、`spotAnisotropy` | 相函数方向性参数，范围 −0.85 至 0.85。默认分别为 0.6 和 0.3 |
| `lightSteps` | 每束光的分层采样数，4 至 64，默认 16 |
| `volumeShadows` | 默认启用。读取同帧的太阳级联和聚光灯图集 |
| `fullResolution` | 默认关闭。启用后按视口原生尺寸计算散射 |
| `causticStrength`、`causticDepthMeters` | 焦散强度为 0 至 3，默认 0。参考深度为 1 至 50 米，默认 10 米 |
| `snowDensity`、`snowBrightness` | 每立方米 0 至 8 个粒子，默认 0。亮度为 0 至 8，默认 1。任一为零时关闭海雪 |
| `driftMetersPerSecond` | 世界空间漂移速度，各轴每秒 −5 至 5 米，默认 (0.075, −0.035, 0.025) |
| `wideGlow`、`vignette` | 水下宽辉光和暗角，范围各为 0 至 1，默认各为 0 |
| `defocusPixels`、`focusDistanceMeters` | 弥散圈半径为 0 至 6 像素，默认 0。对焦距离为 0.1 至 1,000 米，默认 5 米 |
| `diagnostic` | 0 正常画面，1 归一化水程，2 界面方向，3 线性 RGB 透射，4 反射与折射分区，5 直接光入散射，6 焦散，7 海雪 |

界面方向图以橙色表示入水，以青色表示出水。深蓝为水中实体或积分终点，灰色为空气。
反射分区图以红色表示全反射，以绿色表示折射窗口。蓝色通道表示二次射线命中可见物体的权重。
焦散图用橙红表示聚光，蓝色表示散光。海雪图只显示粒子贡献。
读取透射数值时关闭色调映射、辉光与抗锯齿，并对截图执行逆 sRGB 转换。
浮点核对使用 `AzureRender.WaterTransportGpu`。
[动态复核](../../tests/ocean/check_motion.py)检查暂停恢复、海雪视差、昼夜和光纹定位。
`west-flux` 与 `east-flux` 两个正交机位相隔半米。画面高 540 像素，对应三米。
对照时关闭鱼群和随级联变化的遮挡，按 90 像素平移对齐同一片海床。

视图处理一盏太阳和一盏聚光灯。聚光灯优先选择可见列表中首个拥有投影页的灯。
启用体积投影时，缺少投影页的聚光灯只参与表面着色，日志给出诊断。
同帧光源均关闭时跳过散射采样。独立雾室可只启用聚光灯并设置 `boundedByOcean=false`。

悬沙和高度层的积分方式、帧图读写与边界条件见[水程与界面](../architecture/water-medium.md)。

## 光照与岸线

体积云优先读取当前视图发布的太阳光。
独立运行时，体积云按相同顺序读取启用的大气组件。
缺少有效大气组件时，云层使用 `EnvironmentSun` 的默认值。

海面只读取所选节点上启用的 `azure.shoreline`。
每帧重新确定岸线和弯曲参数。
视图持有本帧的参数副本，节点引用仅在准备阶段有效。

正坡度岸线通过 `ocean.shore-transport` 接收外海波列。
水深、水平通量和泡沫共用沿岸移动的网格。
零坡度只按不透明底床计算浅水光照与碎浪。
水动力条件和历史管理见[海面参数](../../src/render/features/ocean/README.md)。

正坡岸可同时接收多个静态障碍物。
在可见网格节点上挂载 `azure.shore-obstacle` 第 1 版。
布尔属性 `enabled` 默认为真。只投影不透明三角形。
隐藏节点、移除组件或关闭该属性后，网格退出水动力计算。
障碍物作用于浅水网格内的水深、通量和泡沫。
配置与适用范围见[潮汐岬](../../projects/OceanCoast/shore-interface.md#礁石与浅水)。

## 验证入口

`AzureEngine.EnvironmentComponents` 检查大气启用、停用和移除。
`AzureRender.FftOceanGpu` 与 `AzureRender.CloudTransportGpu` 检查多节点选择。
`AzureRender.Pipeline` 验证大气切换与独立云层的组合行为。

## 海天短测复算

在引擎根目录用受管 Python 运行 [帧预算检查](../../tests/ocean/check_frame_budget.py)。
每次输入同一场景的一个或多个播放器 `timing.json`。工具从同目录读取原始
`timing.csv`，分通道诊断另需 `timing.passes.jsonl`。

```powershell
$python = "build/reinstall-environment/venv/Scripts/python.exe"
& $python -B tests/ocean/check_frame_budget.py OceanCoast $before $after
& $python -B tests/ocean/check_frame_budget.py OceanCoast --profile $profile
& $python -B tests/ocean/test_frame_budget.py
```

近岸连续运动对照使用相同的轨道相机、固定 60 Hz 步进和动作序列。
相机目标为 `[-3, 1, 3]`。第 0 帧设置焦点，第 1 至 599 帧各提交一次
`camera` 动作，水平输入为 0.5，垂直输入和滚轮输入均为 0。
将播放器的 `--runtime-report` 写到各自计时文件旁的 `runtime.json`。
以下命令核对已登记的近岸轨迹。

```powershell
$orbit = "d17648bf9490be2b67c5b1b1897498132a38fcde496d137d1f690bad1d09d3d9"
& $python -B tests/ocean/check_frame_budget.py OceanCoast --orbit $orbit $before $after
```

`--orbit` 逐帧核对相机位置、目标和视场摘要，要求计分期有 480 个不同机位，
动作无延迟，输出采用原生分辨率。整段回放中不透明快照复用次数为 0，
阴影复用次数为 1。轨迹或复用条件不符时，命令返回非零退出码。

每份记录对应原生 1920×1080 离屏不限速的连续 600 帧。
检查覆盖预热帧的完整性。计分窗口为第 121 至 600 帧，P95 使用线性插值。
CPU 按工作耗时统计，上限为 8 ms。GPU 使用整帧时间。

| 场景 | 计时记录中的模型 | GPU P95 上限 | 稳态诊断通道数 |
| --- | --- | ---: | ---: |
| `OceanClouds` 远海 | `test_model.gltf` | 8 ms | 22 |
| `OceanCloudsMesh` 浮标 | `navigation-buoy.gltf` | 8 ms | 26 |
| `OceanCoast` 近岸 | `shore.gltf` | 10 ms | 26 |
| `Observatory` 观测站 | `navigation-buoy.gltf` | 10 ms，试验目标 | 固定 33，太阳圆盘进入画幅时另加 1 |

检查按所选场景核对 `asset` 中的模型文件名，允许各次运行使用独立安装目录。
模型字段缺失或名称不符时拒绝计分。资源版本和关卡配置由运行清单单独核验。

每份输入输出一行 JSON，包含来源摘要、CPU 与 GPU P95、预算判定和最慢的
24 个整帧编号。分通道模式在同一组帧号上计算各通道均值，另列全计分窗口的
均值和 P95。不同通道可并行执行，耗时分位数不能相加。
缺帧、重复通道、无效时间戳或超预算均返回非零退出码，其余输入继续检查。

正式预算采用关闭分通道诊断的记录。固定机位和连续运动分别采集、分别判定。
测量时另存播放器与资源版本、轨迹、供电、温度、频率及逐像素对照。
短测复算只检查计时数据，完整交付沿用[协作与验收](../development-workflow.md)。

### 六个机位

[采集工具](../../tests/ocean/capture_budget.py)为每个机位建立独立工程。
`sea`、`buoy`、`coast` 分别使用远海、浮标和风化礁石近岸的固定相机。
`orbit` 使用上述近岸环绕动作。`station` 固定在下潜脚本第 16.3 秒的机位。
`dive` 从第 10 秒开始移动。两组水下采集的灯光和波面使用相同的起始时间。

在受管调度中每次运行一个机位和一种模式。下例的 `$run` 指向新任务目录。
组名和机位名共同组成输出目录。重测时选择新的组名。

```powershell
$player = "build/ninja-msvc-release/AzurePlayer.exe"
$view = "dive"
& $python -B tests/ocean/capture_budget.py $run whole $view whole --player $player
& $python -B tests/ocean/capture_budget.py $run profile $view profile --player $player
& $python -B tests/ocean/capture_budget.py $run sync $view sync --player $player
& $python -B tests/ocean/check_frame_budget.py Observatory "$run/whole/$view/timing.json"
```

整帧与诊断分别生成 `environment.json`，记录启动窗口、供电和运行中的温度、频率与降频信号。
`--headroom` 可提高启动所需的温度余量。运行中发生热降频时仅保留诊断读数。
以整帧 `summary.json` 中的 `accepted` 判定。同步模式另跑 120 帧，核对验证层和卸载后资源计数。

观测站前两帧记录关卡启动机位。自第 3 帧起相机低于平均水面 3 米以上。
计分期间固定机位只有一个位姿，连续机位有 480 个不同位姿。
诊断的 33 个固定通道包括无截图时的 `capture` 占位。
另按[太阳投影](../../src/render/features/atmosphere/SolarImage.hpp)逐帧核对衍射通道。

复算时保留计时文件旁的 `project/assets/underwater.azurelevel` 与 `runtime.json`。

这两条轨迹保持相机横滚角为零。检查程序读取关卡的太阳方向和圆盘角半径。
在逐帧相机坐标中投影圆盘，核对它与 1920 × 1080 画幅的相交状态。
画幅外的帧按零衍射成本计入对应整帧。计分窗口内的启用帧数见 `activeSamples`。
完整结果见[礁区实拍](../acceptance/ocean/2026-12-25-reef-observatory.md#整帧预算与通道耗时)。
