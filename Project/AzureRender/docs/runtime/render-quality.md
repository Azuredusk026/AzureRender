# 场景画质分级

编辑器与 Player 通过 `render.qualityTier` 选择启动档位。
项目在 `config/engine-settings.json` 保存配置。
调试时可用 `--set render.qualityTier=1` 指定平衡档。
档位、样本数与阴影图集在下次启动时生效。

| 值 | 档位 | 抗锯齿 | 主光图集 | 活动级联 |
| --- | --- | --- | --- | --- |
| -1 | 沿用项目配置，默认 | 读取关卡及单项配置 | 读取单项配置 | 按图集决定 |
| 0 | 低 | 单样点与边缘过滤 | 关闭 | 0 |
| 1 | 平衡 | 2× MSAA | 2048 | 2 |
| 2 | 高 | 4× MSAA | 4096 | 4 |

## Player 存档

带 `--project` 和 `--save-root` 启动时，Player 从项目的 `render-quality` 槽读取 `[1, 档位]`。
第一个整数表示存档版本，第二个整数取上表中的值。
脚本可通过 `try_write_save` 请求下次启动的画质，当前进程保留已创建的渲染资源。
缺失、不可读、版本不符或值越界时保留已有设置，读取过程保持原文件不变。

画质请求写入用户层，项目和命令行设置优先。
显式指定用户设置文件时沿用该文件。编辑器和项目检查模式跳过玩家存档。

## 编辑器操作

打开项目并在设置面板选择“项目设置”。
搜索 `render.qualityTier`，按目标设备选择画质档位。
需要保留高档阴影并降低几何采样成本时，选择高档，再将 `render.msaaSamples` 设为 2。
“清除本层设置”移除选中项的项目值。

面板显示下次启动使用的项目值，并标记跟随档位的单项。
“当前来源”指本次运行采用的来源。
命令行和控制台的显式配置可覆盖项目值。
选择“保存项目设置”后，重启编辑器或启动新的 Player 进程读取配置。
未保存的启动选项在切换项目时随当前项目设置一起替换。

## 独立选项

下面的项目使用高档主光阴影和两个几何样点。

```json
{
  "schemaVersion": 1,
  "values": {
    "render.qualityTier": 2,
    "render.msaaSamples": 2
  }
}
```

显式单项配置优先于任何档位提供的缺省值。
同一键按默认文件、用户、项目、命令行、控制台依次覆盖。
清除最后一个显式值后，单项恢复当前档位的缺省值。
保存时只写入该层显式指定的键。

| 设置 | 取值与适用范围 |
| --- | --- |
| `render.antiAliasing` | 0 关闭，1 边缘过滤，2 超采样，3 时序重建，4 多样点 |
| `render.msaaSamples` | 模式 4 使用 2 或 4，其他模式下该值待用 |
| `render.msaaSharedLighting` | 默认关闭。开启后，符合条件的不透明材质在覆盖样点之间共用光照 |
| `render.compactObjectShadows` | 低档和平衡档按物件阴影实际页数分配深度图集 |
| `render.bloomPyramidLevels` | 0 使用局部滤波，1 至 6 启用[多级泛光](#多级泛光)并受显存预算约束 |
| `render.msaaEdgeFilter` | 多样点解析后启用空间边缘过滤，默认关闭 |
| `render.ssaaLineFilter` | 主视口超采样的[细线过滤](spatial-antialiasing.md#超采样细线过滤)，启动时读取，默认关闭 |
| `render.reuseMsaaAttachments` | 角色快照与主视图共用多样点颜色和深度图像，默认关闭 |
| `render.multisampleStencil` | 档位允许多样点模板附件。场景声明模板时才分配 |
| `render.mainLightShadowQuality` | 0 关闭，1 选 2048 图集，2 选 4096 图集 |
| `render.mainLightShadowFilter` | 0 跟随半影宽度，1 至 5 使用[定宽过滤](#主光阴影过滤) |

场景比例、空间放大、垂直同步和帧率上限独立设置。
`render.scalePercent` 支持 35 至 100 的整数。
显式比例优先于窗口实体的 `azure.scene-sampling` 请求。
低档关闭主光图集后仍保留 16 像素的空深度绑定。
局部光源阴影和项目材质继续沿用场景配置。

## 运行核验

`--runtime-report` 的 `renderQuality` 记录启动档位与生效来源。
`settings` 分项列出值、来源和 `inherited` 标记。
`requestedSamples`、`actualSamples` 和 `fallback` 分别记录请求、实际样本数与回退原因。
单样点渲染器或能力不满足的设备会单列回退。

`renderQuality.sharedLighting` 分别报告请求、着色程序可用性、视图资格与原因。
`disabled` 表示关闭，`catalog-limit` 表示构建时省略了该组程序。
`no-multisampling` 表示视图实际使用单样点或其他抗锯齿模式。
`eligible` 为真时，仍按[各材质的覆盖条件](multisample-shading.md#共享光照)选择着色路径。

`mainLightShadow` 记录图集、存储尺寸与级联数量。
`sceneUpscaling` 记录场景栅格和最终输出尺寸。
多样点源图像按[硬件契约](multisample-shading.md)分配。
主视图读数为 `renderQuality.mainMultisampleAllocatedBytes`。
角色快照读数为 GPU 计时文件中的 `snapshotMultisampleAllocatedBytes`。
这两项相加只计入实际分配的多样点源图像。

## 局部阴影图集

`render.compactObjectShadows` 是启动选项。低档和平衡档默认启用，高档及沿用项目配置时默认关闭。
它控制物件和聚光灯使用的深度图集。主光图集、光源位置、偏移和过滤核由各自配置确定。

图集按逻辑页号排布。每页 1024 × 1024，深度格式为 D16。
首次分配时，最大页号为 0、1、2 至 3 分别使用一列、两列、四列，均为一行。
使用第二行或要求参考栅格时分配完整的四列两行。
单页有效深度数据为 2 MiB，完整图集为 16 MiB。
活动集扩大时可升为完整图集。已经提交的帧保留原图集，所有在途槽解除引用后才释放。
`objectShadowDepthBytes` 统计当前图集与尚未释放的旧图集的深度数据量。
图集尚未分配时为零。

分配失败、页号、描述符与退役行为见 [ObjectShadowAtlasTests](../../tests/ObjectShadowAtlasTests.cpp)。

## 多级泛光

主视图可在启动时选择多级 HDR 泛光。关卡的强度、阈值和启用状态仍由渲染设置控制。

| 设置 | 默认值 | 取值与行为 |
| --- | --- | --- |
| `render.bloomPyramidLevels` | 0 | 0 沿用局部滤波，1 至 6 请求相应的缩小层数 |
| `render.bloomBudgetMiB` | 128 | 1 至 512，所有帧槽合用此显存预算 |
| `render.bloomSpread` | 0.6 | 0 至 1，决定传递给更粗层的泛光权重 |
| `render.bloomWide` | `false` | 归一化重建时扩大滤波范围，扩散量表示最粗层的能量权重 |
| `render.bloomReconstruction` | 0 | 0 归一化，1 逐级二倍缩小，2 逐级四倍缩小 |
| `render.bloomResolution` | 1 | 1 至 10，逐级重建首层的宽度插值比例，单位为十分之一 |

视图准备时按各帧槽的 RGBA16F 图像形状核算容量，分配中检查实际占用。
预算不足、缺少计算能力或格式不支持时记录原因并使用局部滤波。
`--runtime-report` 中的 `bloomPyramid` 分别给出请求层数、可用层数、本帧应用层数、纹理数据量、分配字节数和回退原因。
界面在泛光合成后绘制。

### 归一化重建

每个帧槽使用一张带多级纹理的图像。实际层数受输入短边限制。
显示流程将扩散系数按 255 等分取整，在调色前合成。

广域模式适用于窗光、灯罩和明亮的逆光边缘。建议使用四至六层。
在[场景线性调色](lighting-scenarios.md#场景线性调色)下，首层对每个 HDR 输入样本的红、绿、蓝通道独立提取亮部。
当阈值为 1、过渡为零时，输入 (2, 0.8, 0.4) 的提取结果为 (1, 0, 0)。关闭场景线性调色时，广域模式按最亮通道确定共用提取权重。
首层之后，广域模式合并中心帐篷核和外围八个采样点。
在场景线性调色下，首层将原始辐射的最大通道按覆盖面积取均值，存在泛光纹理的 Alpha 通道。
后续每个双线性采样点的空间权重除以 `1 + 峰值`，再以各点权重之和归一化。
颜色和峰值按相同权重递推。均匀亮面保持原有辐射，孤立强光对周围的贡献减小。
该通道仅用于泛光金字塔内部，界面透明度和场景颜色附件保持独立。
共用原有显存预算和显示合成通道。级间混合权重取扩散量的 `1 / (层数 - 1)` 次方。
单层只保留亮部提取。场景的 `bloomScatter` 优先于项目的 `render.bloomSpread`。
捕获清单的 `bloomSettings.wide` 和 `levels` 记录广域模式与本帧实际层数。
在启用色调映射的场景中，可选择 `toneCurve: "neutral"`，以保留中间调并平滑压缩高光。

### 逐级重建

模式 1 最多使用六层，每次将宽度除以 2。模式 2 最多使用四层，每次将宽度除以 4。
两种模式都受 `render.bloomPyramidLevels` 限制，宽度减至零前停止。
首层宽度在 512 和输入宽度之间按 `render.bloomResolution / 10` 插值，
向下对齐到四像素，限制在 1 与输入宽度之间。各层高度按输入宽高比取整，至少为 1。
以 1280 × 720 输入、分辨率档位 1 和模式 2 为例，四层为 588 × 330、147 × 82、36 × 20、9 × 5。

首层对线性 HDR 输入的各通道分别限幅至 0 至 1000，按场景阈值和过渡宽度提取高光。
粗层按四个相邻采样点的峰值衰减权重，再沿水平和垂直方向分别滤波。
回升时，设有效扩散量为 `s`，当前细层与已合并的粗层按下式相加。

```text
result = fine * min(1, 2 * (1 - s)) + coarse * min(1, 2 * s)
```

场景的 `bloomScatter` 优先于 `render.bloomSpread`。计算阶段使用浮点值。
当扩散量为 0.5 时，各层都完整参与相加。均匀亮面的总增益等于有效层数。
最终输出采用向上取整的半分辨率，显示流程只采样一次。
捕获清单的 `bloomSettings` 保留重建模式 `reconstruction` 和首层分辨率档位 `resolution`。
用运行报告的 `baseWidth`、`baseHeight` 和 `appliedLevels` 核对实际结果。

布局、预算和资源释放见 [BloomPyramidTests](../../tests/BloomPyramidTests.cpp)，逐层读回见 [BloomPyramidGpuTests](../../tests/BloomPyramidGpuTests.cpp)。

## 预览视图

`RenderViewDescriptor` 的 `msaaSamples` 指定几何样点数，`multisampleStencil` 允许深度与模板合用附件。
独立调用方的缺省值分别为 4 和关闭。编辑器预览读取当前项目已经生效的设置。
模板附件使用深度和模板两个方面，深度采样使用独立视图。
多样点解析成功后，预览沿用已解析结果。能力不满足时由单样点路径处理边缘。

视图报告分列 `requestedRasterizationSamples`、`rasterizationSamples`、`multisampleSpatialMode` 与 `multisampleFallback`。
提交、取消和调整尺寸的检查见 [RenderViewSubmissionTests](../../tests/RenderViewSubmissionTests.cpp)。
实际硬件上的两种样点数、双槽读回和回退见 [RenderViewSamplingGpuTests](../../tests/RenderViewSamplingGpuTests.cpp)。

## 主光阴影过滤

在编辑器的项目设置中搜索 `render.mainLightShadowFilter`，或在启动时传入 `--set render.mainLightShadowFilter=2`。
选项独立于几何样本数、图集尺寸、级联分界和物件阴影。
各档默认值为 0。需要控制单次阴影查询的开销时，可选择定宽过滤。

| 值 | 方式 | 单级联一次完整查询的深度比较数 |
| --- | --- | --- |
| 0 | 接触硬化，半影随遮挡距离变化 | 按场景决定 |
| 1 | 最近深度，硬边 | 1 |
| 2 | 四次比较后双线性插值 | 4 |
| 3 | 宽 3 纹素的三角核 | 16 |
| 4 | 宽 5 纹素的三角核 | 36 |
| 5 | 宽 7 纹素的三角核 | 64 |

三角核按接收点的小数位置积分，每个纹素单独补偿接收面深度。
取样限制在本级联内。定宽模式跳过遮挡物搜索和主光深度范围归并。
`mainLightShadowFilter` 在运行报告和采集清单中记录请求、模式及上述比较数。
主光阴影关闭时，模式为 `disabled`，比较数为 0。
接触硬化模式下比较数为 `null`。级联过渡、缓存命中和像素覆盖都会影响整帧实际工作量。

选项与报告见 [MainLightShadowLayoutTests](../../tests/scene_passes/MainLightShadowLayoutTests.cpp)。
[ShadowFilteringGpuTests](../../tests/ShadowFilteringGpuTests.cpp) 在不同接收深度、分数坐标和边界上对照数值积分。

## 主光级联分界

关卡的 `renderSettings.shadowCascadeFractions` 按活动级联数量配置分界比例。
两级使用一个分界，四级使用三个分界。可只提供一组。
未指定的组沿用引擎计算的对数和线性混合分界。
显式比例以相机实际近裁面到阴影远端的距离为基准，最后一级延伸至阴影远端。

```json
{
  "shadowCascadeFractions": {
    "2": [0.375],
    "4": [0.0625, 0.25, 0.5]
  }
}
```

比例须在 0 和 1 之间，严格递增。转换为实际距离后，分界也须严格分离。
空对象、未知级联数、数量不符或非法比例使整个设置更新失效。
独立场景在有显式配置时写入同名可选字段，读取时检查重复项。
编辑器的 `render.settings` 操作支持设置、撤销和重做。
捕获清单中的 `cascadeSplitDistances` 按顺序列出四个距离，未使用的位置补零。

计算与舍入边界见 [CascadedShadowTests](../../tests/CascadedShadowTests.cpp)，保存重开见 [SceneVisibilityTests](../../tests/SceneVisibilityTests.cpp)。

## 多样点解析后的边缘过滤

`render.msaaEdgeFilter` 默认为关闭，可在运行中更改。
多样点解析成功后，启用该项可在显示前附加一次空间边缘过滤。
启用场景放大时，边缘过滤先处理场景分辨率的图像。
单样点回退和其他抗锯齿模式各自使用原有过滤策略。

`sceneUpscaling.edgeFilterExecuted` 记录最近一次成功提交的主视图是否执行了边缘过滤。
`edgeFilterFrames` 统计已执行的提交次数。
实际过滤记录包括单样点边缘模式，判断多样点组合时还需核对 `renderQuality.actualSamples`。
显示路径和累计规则见 [TemporalSettingsTests](../../tests/TemporalSettingsTests.cpp)。

## 快照与主视图共用附件

`render.reuseMsaaAttachments` 是默认关闭的启动选项。
开启时，同一帧槽的快照和主视图可共用多样点 HDR 颜色及深度图像。
格式、样点数、尺寸、后端与槽数都必须匹配。
两个通道各自持有图像视图和帧缓冲，额外颜色附件、显示掩码和解析目标独立。
快照写入和解析完成后，主视图才可覆盖这组图像。
帧图以同一资源标识跟踪两次使用。

`mainMultisampleAllocatedBytes` 包含主视图拥有的图像。
`snapshotMultisampleAllocatedBytes` 仅计入快照新分配的图像。
`snapshotMultisampleReusedBytes` 单列复用量。
统计多样点源图像实际驻留量时，将前两项相加。
容量检查、退役与失败回收见 [SceneMultisamplingTests](../../tests/SceneMultisamplingTests.cpp)。
双槽带模板附件时的颜色、深度和接收标记读回见 [SceneMultisamplingGpuTests](../../tests/SceneMultisamplingGpuTests.cpp)。

## 运行中调整内部渲染尺寸

`render.reuseScalePipelines` 是独立的布尔启动选项，默认关闭。
项目可在设置文件的 `values` 中写入 `"render.reuseScalePipelines": true`。
调试时可用 `--set render.reuseScalePipelines=false` 恢复完整重建。
画质档位、阴影、抗锯齿和内部缩放比例各自沿用原有配置。

窗口和编辑器视口保持原尺寸、采样模式不变时，内部尺寸可独立更新。
引擎等待相关帧结束，重新创建图像、视图、帧缓冲和描述符。
主视图和不透明快照分别保留兼容的多重采样源通道。
保留通道期间，旧尺寸的图像仍可退役。

设备、附件格式、样本数、模板清除、解析策略和接收标记需一致。
角色渲染器还会检查反射、辐照、历史与参考相机等附加资源。
资源条件不满足时，渲染器沿用完整的管线重建流程。
窗口调整和抗锯齿模式切换仍按原有规则重建交换链。

日志 `Scene scale targets rebuilt` 记录输出尺寸、内部尺寸和耗时。
`retainedPass=1` 表示主视图通道兼容，单样点路径也可满足此条件。
角色渲染器保留管线时会输出 `Scene pipelines retained on viewport resize`。
实际样点数以运行报告中的 `renderQuality.actualSamples` 为准。

[采样查询](../../src/app/AzureRenderValidation.cpp)的 `render.sampling.quality` 表示抗锯齿模式。
模式值 4 对应 MSAA，实际样点数可为 2 或 4。
`sceneExtent` 记录内部栅格，`outputExtent` 记录视口输出尺寸。
[计时文件](../../src/app/capture/PerformanceReport.cpp)的 `sceneWidth` 和 `sceneHeight` 对应视口输出。

## 注册与保存

`SettingRegistry::addPreset` 在启动前注册配置表。
一张表可包含 1 至 32 行，每行须含相同字段。
所有字段须已注册、允许写入并通过类型及边界校验。
每个字段只属于一张表，选择器不能再作为表中字段。

设置描述通过 `preset` 和 `presetValues` 公开档位映射。
`pendingInherited` 表示待应用值是否由档位提供。
项目层通过 `stageProjectRestart` 编辑可持久化的启动预设和对应的启动单项。
空值清除项目层选择，当前管线持续使用进程启动时的资源。
保存项目层时仅写入需要保留的显式值。
切换项目时，`loadProjectSettings` 整体替换下一次启动的项目配置。
独立的可持久化启动项也按目标项目取值，例如 `render.bloomPyramidLevels`。
当前视口保留已分配资源，重新启动编辑器或从目标项目单独启动 Player 后读取新值。
校验失败时，运行值和待保存的项目层均保持原值。

设置分层、保存重开与拒绝路径见 [SettingRegistryTests](../../tests/SettingRegistryTests.cpp)。
场景覆盖和运行报告见 [EngineSettingsTests](../../tests/EngineSettingsTests.cpp)。
