# 参数与接口参考

本页集中保存适合查表的稳定契约。设计说明放在其他主题文档中。如果两处内容冲突，以 `CommandLine.cpp`、`RenderSettings.hpp`、Schema、Shader 和自动化测试为准。

## 命令行

### 通用与资源

| 参数 | 值 | 说明 |
| --- | --- | --- |
| `--help` | 无 | 输出帮助并以 0 退出 |
| `--version` | 无 | 输出版本并以 0 退出 |
| `--check-resources` | 无 | 检查安装/开发资源树 |
| `--resource-root` | 目录 | 显式资源根 |
| `--asset` | `.gltf/.glb` | Character 资产。创建场景时必需 |
| `--environment` | 图片或目录 | 等距柱状图或六面 Cubemap 目录 |
| `--smoke-frames` | 正整数 | 渲染固定帧数后退出 |

非法参数输出 Usage 并返回退出码 2。参数值不能缺失或以下一个 `--option` 代替。

### 场景与编辑器

| 参数 | 值 | 说明 |
| --- | --- | --- |
| `--scene-type` | `character/blackhole/sample` | 选择内置 Renderer |
| `--scene` | `.azscene` | 加载场景运行 |
| `--create-scene` | `.azscene` | 从 `--asset` 创建场景 |
| `--editor` | `.azscene` | 打开编辑器 |

`--scene`、`--create-scene` 和 `--editor` 互斥。`--create-scene` 必须配合 `--asset`。

### 输出、Capture 与 Timing

| 参数 | 值 | 说明 |
| --- | --- | --- |
| `--width` | 64-7680 | 输出宽度，默认 1280 |
| `--height` | 64-4320 | 输出高度，默认 720 |
| `--capture-dir` | 空目录 | 确定性 PNG 输出目录 |
| `--capture-frames` | 正整数 | 捕获帧数 |
| `--capture-fps` | 1-240 | 固定模拟帧率，默认 60 |
| `--portfolio` | 无 | 使用作品集演示时间线 |
| `--technical-sequence` | 无 | 五章技术序列并启用 Portfolio/Timing |
| `--gpu-timing` | 无 | 启用 Timestamp Query |
| `--gpu-timing-output` | JSON 路径 | 启用 Timing 并写 JSON |
| `--hud` | 无 | 显示 HUD，同时启用 Timing |

`--capture-dir` 与 `--capture-frames` 必须一起使用。Technical Sequence 至少需要 5 帧，总帧数还要能被 5 整除。它不能与 `--qa-*` 组合。

#### PNG 序列

宿主配置采集会话时读取以下环境变量。单次截图沿用默认压缩。

| 变量 | 有效值 | 默认和回退 |
| --- | --- | --- |
| `AZURERENDER_CAPTURE_WRITERS` | 单个数字 1 至 4，指定并发写入数 | 1 |
| `AZURERENDER_CAPTURE_PNG` | `store`，使用零压缩级别的 DEFLATE 流 | 默认无损压缩 |

两种编码均原样保存 RGBA8 像素。零压缩模式在 1920 × 1080 时每张约 8.3 MB。
长序列可用[流式采集](../tests/ocean/sky-edit.md#流式采集)限制同时留在磁盘上的原图数量。

### Character QA

| 参数 | 可选值 |
| --- | --- |
| `--qa-camera` | `scene`、`full-body-front`、`face-front`、`face-three-quarter`、`back-detail`、`lighting-sweep` |
| `--qa-camera-pose` | 世界坐标中的相机位置和注视点共六个数值，最后一个数值为纵向视野角，单位为度 |
| `--qa-light` | `scene`、`neutral-material`、`stylized-key`、`specular-rim`、`rear-emissive` |
| `--qa-effect` | `toon`、`shadow`、`hair-kk`、`rim`、`specular`、`emissive`、`outline`、`face-sdf`、`overlay`、`bloom` |
| `--qa-effect-state` | `enabled`、`disabled`、`isolation` |
| `--qa-isolation` | 见下表 |
| `--no-stylized` | 关闭风格化光照 |
| `--no-inner-outline` | 关闭内部描边 |
| `--diagnostic-view` | `beauty`、`normal`、`outline`、`shadow` |

`--qa-effect-state` 必须配合 `--qa-effect`。

`--qa-camera-pose` 与 `--qa-camera scene` 配合使用，适用于 Player 的场景采集。相机采用居中的透视投影，继承当前近远裁剪面。纵向视野角范围为 1 至 179 度，注视点与相机位置须形成非竖直方向。关卡和动画继续使用项目原有数据，采集清单记录实际位姿和镜头参数。

QA Isolation：

```text
beauty             albedo              world-normal
depth              diffuse-band        shadow-visibility
hair-kk            rim                 specular
emissive           outline             shadow-map
material-id        style-mask          ambient
direct-diffuse     shadow-tint         face-sdf
overlay            bloom
```

### Blackhole

| 参数 | 可选值 |
| --- | --- |
| `--blackhole-quality` | `performance`、`balanced`、`cinematic` |
| `--blackhole-camera` | `front`、`orbit-left`、`high`、`close`、`over-shoulder` |

质量参数：

| 档位 | Max Steps | Samples/Pixel | Near Step Scale |
| --- | ---: | ---: | ---: |
| Performance | 600 | 1 | 0.85 |
| Balanced | 1100 | 1 | 0.65 |
| Cinematic | 1800 | 4 | 0.48 |

### Render Path

`--render-path` 接受：

- `traditional`：独立 Render Pass。
- `subpasses`：Subpass 路径选择。
- `dynamic`：Dynamic Rendering 路径选择。

它们属于渲染路径对照契约。性能报告必须记录所选值，不能混合比较。

## 角色快捷键

| 按键 | 行为 |
| --- | --- |
| `1`-`4` | 固定全身方向机位 |
| `5` | 脸部近景 |
| `6` | Portfolio 环绕镜头与风格化展示预设 |
| `Left/Right` | 微调模型旋转 |
| `Space` | 暂停/继续自动旋转 |
| `7/8` | 上一段或下一段动画 |
| `9` | 查看时间轴状态 |
| `0` | 依次切换合成诊断画面 |
| `R` | 以标准速度开始自动旋转 |
| `F1` | Azure Gallery |
| `F2` | Endfield Industrial |
| `F3` | Neutral Material Check |
| `F4` | 暂停/继续动画 |
| `F5/F6` | 调整 Diffuse Band |
| `F7/F8` | 调整 Style Mask |
| `F9` | 切换风格化光照 |
| `F10` | 切换内部描边 |
| `F11` | 重启动画 |
| `F12` | 保存 PNG |
| `H` | 显示/隐藏 HUD |

编辑器另使用 `Ctrl+Z`/`Ctrl+Y` 执行 Undo/Redo。

## RenderSettings v20

[场景设置](../src/render/RenderSettings.hpp)保存关卡默认值。各图像特性通过
[默认字段](../src/render/features/FeatureDefaults.hpp)供编辑器读写。视图从 `featureSettings` 读取本帧生效的覆盖值。

| 字段 | 默认值 | 有效范围/语义 |
| --- | --- | --- |
| `sceneType` | Character | Character、Blackhole、Sample、PathTracing |
| `pipeline` | 未指定 | 指定时优先按 `pipelineId` 和 `featureIds` 选择渲染器与特性 |
| `antiAliasing` | 1 | 0 关闭，1 边缘自适应，2 超采样，3 时域，4 多重采样 |
| `renderPath` | Traditional | Traditional、Subpasses、DynamicRendering |
| `cameraNear` | 0.1 | 0.01 至 10 米 |
| `cameraFar` | 100 | 大于近裁剪距离，至多 5000 米 |
| `shadowDistance` | 100 | 大于近裁剪距离，至多为远裁剪距离 |
| `stylizedLightingEnabled` | true | Character 风格化总开关 |
| `styleMaskStrength` | 1.0 | 0-2 |
| `diffuseBandThreshold` | 0.40 | 0.05-0.95 |
| `showcasePreset` | 0 | Look Catalog 索引 |
| `innerOutlineEnabled` | true | 屏幕空间描边 |
| `silhouetteOutlineEnabled` | true | 几何背面壳描边 |
| `diagnosticView` | 0 | 依次为最终画面、世界法线、内部描边、阴影图、深度，索引为 0 至 4 |
| `morphWeights` | `[0,0]` | 两个当前 Morph Target Weight |

### FaceSdfSettings

| 字段 | 默认值 | 范围 |
| --- | ---: | ---: |
| `enabled` | true | Boolean |
| `mirrorHorizontal` | false | Boolean |
| `threshold` | 0.50 | 0-1 |
| `softness` | 0.08 | 0.001-0.5 |
| `noseShadowStrength` | 0 | 0-1 |
| `jawShadowStrength` | 0 | 0-1 |
| `shadowColor` | `[0.55,0.36,0.34,0.55]` | 每通道 0-1 |

### Shadow、Bloom、Outline 与 Grade

| 字段 | 默认值 | 范围 |
| --- | ---: | ---: |
| `shadow.maximumFilterRadiusTexels` | 8 | 1-16 |
| `bloom.enabled` | true | Boolean |
| `bloom.threshold` | 1.05 | 0-8 |
| `bloom.strength` | 0.16 | 0-2 |
| `bloom.softKnee` | 0 | 0 至 1，亮度阈值的过渡比例 |
| `bloom.scatter` | 未指定 | 0 至 1，缺省沿用宿主的金字塔扩散比例 |
| `outline.strength` | 0.40 | 0-2 |
| `outline.depthThreshold` | 0.18 | 0.001-2 |
| `outline.normalThreshold` | 0.20 | 0.001-1 |
| `outline.color` | `[0.008,0.013,0.022]` | 每通道 0-8 |
| `grade.exposureEv` | 0 | -8 至 8 |
| `grade.saturation` | 1 | 0-2 |
| `grade.contrast` | 1 | 0-2 |
| `grade.tint` | `[1,1,1]` | 每通道 0-2 |
| `grade.toneMappingEnabled` | true | Boolean |

`characterPresentation` 还包含 Background 和 Platform 开关。`blackhole` 保存 Quality 和 Camera。

## Showcase Look Catalog v1

| 索引 | 名称 | 用途 |
| ---: | --- | --- |
| 0 | Azure Gallery | 默认公共展示与回归 |
| 1 | Endfield Industrial | 低饱和、冷环境角色展示 |
| 2 | Neutral Material Check | 降低 Bloom/轮廓干扰的材质检查 |
| 3 | Specular Rim | 镜面和 Rim 检查 |
| 4 | Rear Emissive | 背面与自发光检查 |

Catalog 文件只拥有 Grade、Bloom 和 Outline 数据。

## 材质画像 v1 与 v2

材质分类与开关见下表。v2 的 `stylizedToon` 着色参数、颜色空间和贴图槽位见
[风格化赛璐璐材质](runtime/stylized-toon-material.md)。

### Material Class

| 数值 | 名称 |
| ---: | --- |
| 0 | `generic` |
| 1 | `skin` |
| 2 | `face` |
| 3 | `hair` |
| 4 | `fabric` |
| 5 | `metal` |
| 6 | `eye` |
| 7 | `overlay` |
| 8 | `emissive` |
| 9 | `showcase` |

### Feature Bit

| Bit | 名称 |
| ---: | --- |
| `1 << 0` | `stylized-shadow` |
| `1 << 1` | `hair-anisotropy` |
| `1 << 2` | `face-sdf-eligible` |
| `1 << 3` | `emissive-mask` |
| `1 << 4` | `overlay` |
| `1 << 5` | `neutral-fallback` |
| `1 << 6` | `brow-overlay` |

### Alpha Mode

| 数值 | glTF 名称 |
| ---: | --- |
| 0 | Opaque |
| 1 | Mask |
| 2 | Blend |

### Face SDF Profile

必需字段包括 `schemaVersion`、`texture`、`texCoord=0`、`channel` 和 `maskChannel`。还需要 `shadowOnLowValues`、`horizontalAxis` 和 `headNode`。通道可以是 `r/g/b/a`。水平方向可以是 `left-to-right` 或 `right-to-left`。

## 网格描述符集

[视图着色器接口](architecture/render-pipeline.md#场景着色器接口)给出各块的绑定与字节数。
集合 0 和集合 2 按视图及帧槽分配，集合 1 按材质和绘制资源选择。

| 集合 | 绑定 | 数据 |
| --- | --- | --- |
| 0 | 0 | `ViewUniforms`，相机、矩阵、时间、裁剪区间和视口，共 144 字节 |
| 0 | 1 | `LightingUniforms`，分簇、级联、探针和角色照明，共 304 字节 |
| 1 | 按变体启用 | 材质贴图、关节、实例、阴影贴图、辐照度和表面数据 |
| 2 | 0 至 3 | 面部距离场、平面反射、天空基础参数、参考相机 |
| 2 | 4 至 7 | 屏幕空间反射、表面诊断、天空细节、物体阴影光栅 |

集合 1 的纹理索引路径从绑定 1 读取纹理数组。固定路径用绑定 1 至 8 分别读取底色、法线、
金属度与粗糙度、环境、镜面与自发光、风格遮罩、MatCap 和头发数据。
关节矩阵使用绑定 10，实例数据使用绑定 13。材质纹理在导入文件中的命名与采样规则见
[风格化赛璐璐材质](runtime/stylized-toon-material.md)。

## 最终显示合成

[显示管线](../src/render/features/screen_effects/DisplayPipelines.cpp)按输出目标选择变体。
下表的绑定独立于网格描述符集。推送常量携带描边、诊断、曝光、色调、泛光和调色参数。

| 绑定 | 数据 |
| --- | --- |
| 0 至 3 | 法线、深度、阴影和场景颜色 |
| 4 | 地面网格的视图投影和颜色参数 |
| 5 | 调色查找表 |
| 6 至 8 | 当前显示遮罩和两个历史遮罩 |
| 9 | 启用多级泛光时的金字塔结果 |

## Blackhole Descriptor

Raw Trace：

| Binding | 语义 |
| ---: | --- |
| 0 | Camera、Physics、Disk 和 Quality Uniform |
| 1 | Environment Texture |

Temporal：

| Binding | 语义 |
| ---: | --- |
| 0 | Blend/Bloom/Render Width Uniform |
| 1 | Current Raw Frame |
| 2 | Previous History |

## 场景渲染器扩展

装载前查询能力。装载完成后，每帧更新快照、声明通道并录制命令。
提交成功时调用 `onFrameSubmitted`，取消本帧时调用 `onFrameAbandoned`。
目标尺寸或交换链变化时按[视图生命周期](runtime/view-renderer.md)重建相应资源，卸载时调用 `onUnload`。

`SceneRendererCapabilities`：

- `requiresSceneDepth`，默认 true。
- `requiresSceneNormal`，默认 true。
- `diagnosticViewNames`，不能为空且第 0 项必须为 `Beauty`。

`SceneFrameData` 提供时间、RenderSettings、相机、旋转、QA、Capture、编辑器选择/Gizmo 和 Swapchain 尺寸。

[RenderContext](../src/render/RenderContext.hpp) 为场景宿主保留直接字段访问。
[设备层](../src/render/RenderDeviceContext.hpp)提供设备、后端、分配器和容量上限。
[视图层](../src/render/RenderViewContext.hpp)提供尺寸、格式、采样和目标。
[帧层](../src/render/RenderFrameContext.hpp)在声明期间借用录制绑定与黑板。

资源由原所有者回收。图回调按值捕获执行时所需的句柄。
各层的使用期限见[视图资源](architecture/render-view-resources.md)。

[场景渲染器注册表](../src/extensions/ExtensionRegistry.hpp)使用 `SceneRendererCapabilities::kApiVersion`，当前为 23。视图通过 `RenderViewContext` 提供特性清单和目标相机解析函数。

`ISceneRenderer::registerViewPasses` 使用本视图的黑板。渲染器从 `SceneFrameData::playback` 读取运行时冻结的播放状态。图形管线描述支持固定模板状态，渲染通道附件描述支持显式清除模板。

| 内置渲染器 | 能力 |
| --- | --- |
| `character` | geometry、editor、capture |
| `blackhole` | fullscreen、temporal、capture |
| `pathtracing` | geometry、progressive、capture |
| `sample` | sdk-example、capture |

## `.azscene` v14

[场景文档](../src/runtime/SceneDocument.hpp)保存场景标识、资源、节点、局部灯、反射探针、辐照度、雾和渲染设置。
节点基础字段如下，材质槽、物体阴影和渲染组件由节点附加配置提供。

```text
id, name, parentId, resourceId, visible
translation[3], rotation[3], scale[3]
prefabSource, instanceOf
```

[场景读写](../src/runtime/SceneDocument.cpp)支持读取版本 1 至 14，保存使用当前版本。场景版本与 `RenderSettings` 版本分别校验。

## 版本索引

| 契约 | 版本 |
| --- | ---: |
| 应用 | 0.1.0-rc1 |
| 场景渲染器注册 API | 23 |
| `azure.camera` 组件 | 2 |
| `CameraViewDescriptor` 布局 | 3 |
| RenderSettings | 20 |
| `.azscene` | 14 |
| 材质画像 | 1、2 |
| Face SDF Profile | 1 |
| Showcase Look Catalog | 1 |
| Toon Ramp Profiles | 1 |
| `.azureproject` / `.azurelevel` / `.azureprefab` | 1 |
| `game_manifest.json`（AzureGame） | 1 |

## 权威代码位置

| 主题 | 位置 |
| --- | --- |
| CLI | `src/app/CommandLine.cpp` |
| 帧输入与视图执行 | [帧输入](../src/app/AzureRenderFrame.cpp)、[视图执行](../src/render/ViewRenderer.cpp) |
| Vulkan 资源 | `src/app/AzureRenderResources.cpp`、`AzureRenderPipeline.cpp`、`AzureRenderDescriptors.cpp` |
| 采集与统计 | [输出清单](../src/app/capture/CaptureManifest.cpp)、[帧计时](../src/app/capture/PerformanceReport.cpp)、[运行报告](../src/app/reporting/RuntimeReport.cpp) |
| Renderer 契约 | [场景接口](../src/extensions/ISceneRenderer.hpp)、[设备、视图与帧](architecture/render-view-resources.md)、[黑板键](../src/render/UniversalFrameData.hpp) |
| Registry | `src/extensions/ExtensionRegistry.hpp`、`src/scenes/BuiltinRendererCatalog.cpp` |
| Settings | `src/render/RenderSettings.*` |
| glTF | `src/assets/GltfLoader.*` |
| 程序化内容 | `src/assets/generators/ProceduralContracts.hpp` |
| 刚体动作 | `src/assets/generators/RigTextContracts.hpp` |
| 受控几何编译 | `src/devtools/GeometryProcessCompiler.*` |
| Character | `src/scenes/CharacterSceneRenderer.*`、`shaders/mesh.*` |
| Blackhole | `src/scenes/BlackholeSceneRenderer.*`、`shaders/blackhole*.frag` |
| Composite | `shaders/inner_outline.frag` |
| Scene | `src/editor/SceneModel.*` |
| Material Schema | `schemas/azure_render_material.schema.json` |
