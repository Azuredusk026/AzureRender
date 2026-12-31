# 从项目入口读到一帧提交

以[星轨仪](../../examples/render-only/create_demo.py)为例，跟踪主视图从项目加载到命令提交的路径。
示例的 `runtime.systems` 为空，三盏灯和相机来自关卡数据。
要复现实验，先按[工程入口](../../README.md)构建，再打开[渲染图查看器](../../examples/render-graph/inspect.html)。
也可以直接下载[首帧报告](../acceptance/render-core/view.json)，在查看器里选择“打开 JSON”。

## 一帧的职责

```mermaid
flowchart TD
    project["项目数据与模块"] --> runtime["运行时与资产"]
    runtime --> view["宿主选择相机与视图"]
    view --> scene["场景声明通道与读写"]
    scene --> graph["渲染图编译"]
    graph --> recorder["图形与计算命令录制"]
    recorder --> device["队列提交与资源退役"]
    graph -. "请求报告时" .-> snapshot["仅含值的图快照"]
```

图中实线表示一次执行的先后关系。构建依赖沿各模块声明的接口连接。
例如空设备测试可以直接装配场景和图，省去窗口、项目和图形设备。

## 项目怎样进入引擎

[根工程](../../CMakeLists.txt)选定一个项目模块。
[项目入口](../../src/gameplay/ProjectModule.hpp)声明模板创建、系统登记、旧配置和回放附加字段。
[纯渲染模块](../../examples/render-only/RenderOnlyModule.cpp)提供空配置。
[宿主装配](../../src/app/ProjectRuntimeAssembly.cpp)只在项目未声明运行配置时使用兼容值。

[Player](../../src/player/main.cpp)的 `--check-project` 路径会检查资源和启动关卡。
项目可以加载时，再检查渲染器的选择。
星轨仪使用 `character`，它负责通用网格、材质、灯光和可选蒙皮。
[渲染器目录](../../src/scenes/BuiltinRendererCatalog.cpp)把标识映射到工厂。

## 视图诊断

星轨仪命令中的 `--qa-camera scene --qa-light scene` 使用关卡相机和灯光。
[命令行](../../src/app/CommandLine.cpp)和[宿主](../../src/app/AzureRenderApp.cpp)共用[预设表](../../src/app/QaProfile.cpp)。
[展示控制](../../src/app/view/InspectionControls.cpp)按项目设置选择展示模式，挂接场景后应用取景和灯光。
[视口导航](../../src/app/view/ViewNavigation.cpp)处理运行时相机接管、编辑视口覆盖与主体构图。
单独选用 `--render-path` 会保留原有取景。

[隔离视图](../../src/app/QaIsolation.hpp)给出材质和后处理各自的模式编号。
`--qa-isolation roughness` 可观察粗糙度，`pre-grade` 可观察调色前的合成结果。
后者保留泛光，曝光和调色覆盖只作用于本帧。
[命令行测试](../../tests/CommandLineTests.cpp)核对模式映射、场景保留与覆盖顺序。

## 首次加载和逐帧工作

| 观察点 | 源码入口 | 应核对的条件 |
| --- | --- | --- |
| 场景建立 | [CharacterSceneRenderer.cpp](../../src/scenes/CharacterSceneRenderer.cpp) | 加载、复用、视口变更和卸载由同一生命周期驱动 |
| 逻辑设备 | [AzureRenderDevice.cpp](../../src/app/AzureRenderDevice.cpp) 与 [VulkanRhi.cpp](../../src/rhi/VulkanRhi.cpp) | 追踪创建设备时启用的功能，检查采样与缓冲区上限 |
| 材质需求 | [SceneSurfaceDemand.hpp](../../src/render/scene_passes/SceneSurfaceDemand.hpp) | 根据场景使用的表面选择管线，按需准备透明分支 |
| 实例范围 | [RenderBatching.hpp](../../src/scene/RenderBatching.hpp) 与 [CharacterInstances.cpp](../../src/scenes/CharacterInstances.cpp) | 物体、实例和阴影命令能定位到相应的实例区间 |
| 灯光分簇 | [CharacterLighting.cpp](../../src/scenes/CharacterLighting.cpp) 与 [ClusteredLightGrid.hpp](../../src/render/ClusteredLightGrid.hpp) | 接收范围有别时，索引共享仍要保持成员和顺序 |
| 表面求值 | [材质分派](../../shaders/mesh.frag)与[风格化着色](../../shaders/stylized_toon.glsl) | 依据材质模型核对阴影、受光限幅、边缘光与贴图输入 |
| 着色器接口 | [相机](../../shaders/surface_camera_fields.glsl)、[材质](../../shaders/material_push.glsl)和[光源](../../shaders/cluster_light_ranges.glsl) | 用[编译产物与宿主记录](../../tests/SceneMaterialFrameTests.cpp)核对关键偏移、绑定和步长 |
| 主视图录制 | [AzureRenderFrame.cpp](../../src/app/AzureRenderFrame.cpp) | 对照 `drawFrame` 和 `recordView`，检查帧槽退休、输入冻结、图录制与队列提交 |
| 视图组装 | [ViewRenderer.cpp](../../src/render/ViewRenderer.cpp) 与[视图输入](../../src/render/ViewRenderer.hpp) | 跟踪相机输出、采样模式与时序历史，核对取消录制后保留的已提交内容 |
| 相机顺序 | [相机注册表](../../src/runtime/camera/CameraRegistry.cpp) | 先解析离屏相机依赖，再选择主视图并安排叠加视图 |
| 通道声明 | [特性调度](../../src/extensions/RenderFeatureSchedule.cpp)与[帧数据](../../src/render/UniversalFrameData.hpp) | 核对稳定事件顺序、当前视图的黑板与资源读写 |
| 显示管线 | [DisplayPipelines.cpp](../../src/render/features/screen_effects/DisplayPipelines.cpp) 和[失败注入](../../tests/DisplayPipelinesTests.cpp) | 比较调色、屏幕噪点与 HUD 的目标、混合、布局和生命周期 |

修改项目资源时，先核对 [SceneSurfaceDemand](../../src/render/scene_passes/SceneSurfaceDemand.hpp) 和实际材质。
例如移除透明材质后，观察实际视图中哪些合成通道仍有消费者。
分簇索引数量与显存容量、GPU 时间分别计量，三者不能直接换算。

## 声明为什么会被裁剪

先跑[无设备示例](../../examples/render-graph/README.md)。
[示例代码](../../examples/render-graph/main.cpp)声明四个通道，只标记直方图为输出。
从输出回溯，`measure exposure` 需要颜色，`shade` 需要 `bin lights` 写出的光源分桶。
`inspect tiles` 只读取分桶，缺少下游消费者，因此被裁剪。

比较 `--split-queues` 与默认编译的资源槽位。
两块缓冲区大小相同、用途相同，逻辑访问区间也分开。
在不同队列族之间交接所有权时，还要满足同步条件。
本例只向编译器传入队列族编号，运行不需要真实的异步计算队列。

| 编译步骤 | 入口 | 阅读重点 |
| --- | --- | --- |
| 声明 | [CharacterGraph.cpp](../../src/scenes/CharacterGraph.cpp) | `registerPasses` 将资源用途和命令回调交给图 |
| 调度 | [RenderGraphSchedule.cpp](../../src/render/graph/RenderGraphSchedule.cpp) | 声明编号、执行次序、依赖和被裁剪的通道 |
| 临时资源 | [RenderGraph.cpp](../../src/render/RenderGraph.cpp) | `planTransientSlots` 根据生命周期和兼容条件安排槽位 |
| 同步 | [RenderGraphSynchronization.cpp](../../src/render/graph/RenderGraphSynchronization.cpp) | 读写用途、布局和队列族对应的屏障 |
| 诊断 | [RenderGraphSnapshot.hpp](../../src/render/graph/RenderGraphSnapshot.hpp) | 快照保留诊断值，导出后无需持有图或设备 |

## 实际录制与复核

[recordView](../../src/app/ViewExecution.cpp)编译当前视图并交给命令录制器。
[FrameExecutionHost](../../src/app/FrameExecutionHost.cpp)衔接帧槽、录制、提交和退役。
排查提前复用时，先跟踪[帧槽](../../src/app/FrameExecutionSlots.hpp)的提交和完成序号。
按交换链图像编号单独核对呈现用的信号量。
[C++ 空设备检查](../../tests/NullRhiPassTests.cpp)覆盖绘制顺序和资源释放。
真实驱动上的同步与画面仍要通过设备检查。

运行 Player 时加入 `--render-graph-output` 和一个新文件路径。
将报告拖入查看器，选择主视图中的一个合成通道，逐项检查依赖和资源访问。
修改星轨仪的补光强度后再录一帧。颜色可以变化，而通道依赖可以保持不变。
图报告说明数据怎样流转，GPU 耗时请使用时间戳测量。

## 代码归属

| 需求 | 放置位置 | 可复用的验证方式 |
| --- | --- | --- |
| 项目有自己的交互或任务规则 | 按项目入口提供工厂，在项目配置里选择系统 | [空项目首个固定步](../../tests/RenderOnlyProjectTests.cpp) |
| 新通道需要临时纹理或缓冲区 | 在场景中声明读写，在通道中负责具体绘制 | [渲染图测试](../../tests/RenderGraphTests.cpp) |
| 改变光源索引存储方式 | 分簇算法和接收范围 | [接收者对照](../../tests/ClusteredLightReceiverTests.cpp) |
| 增加一种设备能力 | 设备接口、能力检测和后备路径 | [逻辑设备选项](../../tests/VulkanDeviceOptionsTests.cpp)与[空设备契约](../../tests/NullRhiTests.cpp) |
| 改变采集字幕或计时显示 | 宿主的[时间表](../../src/app/TechnicalSequence.hpp)与[文字组装](../../src/app/HudGeometry.cpp) | [布局与分段测试](../../tests/HudGeometryTests.cpp) |

动画与物理沿用 ozz 和 Jolt 的适配层。
评价渲染实现时，可以从实例构建、着色、图编译和命令录制分别核对。
