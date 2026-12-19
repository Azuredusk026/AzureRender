# 渲染管线与可执行功能

## 选择和实例

`RenderPipelineSelection` 使用字符串选择渲染管线和功能。
`createRenderPipeline` 为每个打开的视图独立创建实例。
渲染器和功能沿用 `ExtensionRegistry` 的版本与依赖检查。
功能选择应显式包含所需依赖，实例按注册依赖顺序挂载。

内置入口由 `BuiltinRendererCatalog::createRegistry` 提供。
旧场景类型、字符串标识和文档选择沿用当前映射。
旧渲染器的声明、资源释放和逐帧提交通知由适配层转发。

## 视图生命周期

管线在渲染器就绪后挂载所选功能。
增量加载沿用渲染器的预算和就绪结果。
挂载失败时，管线先清理当前功能，再逆序释放已挂载项。
功能应支持在部分挂载完成时执行 `detach`。

每帧先更新渲染器，再调用已挂载功能的 `prepare`。
功能通过 `declarePasses` 声明资源用途和命令回调。
`RenderFeatureStage` 决定声明位于场景之前或之后。
执行顺序由资源用途和显式通道依赖决定。

视图尺寸变化由 `resize` 通知。
宿主应在命令录制结束和设备提交退休以后关闭视图。
带功能的管线通过重新加载应用场景级资源变化。
空功能选择沿用渲染器现有的场景复用判断。

## 全屏绘制与着色器所有权

[FullscreenTriangle](../../src/render/FullscreenTriangle.cpp) 为一批同步管线持有顶点模块。
`target` 默认关闭深度读写、剔除和混合，写入一个颜色附件。
调用方选择布局、渲染通道和附件数量，按需配置深度比较、混合与写入掩码。
返回的管线由调用方销毁。

时域重建的复制和解析共用顶点模块。
黑洞的追踪、时域过滤和合成在加载或重建时共用一份顶点模块。
路径追踪和多重采样解析各自保留深度比较规则。
屏幕效果由输入类型决定是否混合。

[ScopedShaderModule](../../src/rhi/ScopedShaderModule.hpp) 从字节码创建临时模块。
模块可移动，作用域退出时释放一次。
`get()` 返回借用句柄，创建管线的任务须在模块释放前结束。
材质缓存持有的模块由对应缓存回收。

## 角色材质管线

[CharacterPipelines](../../src/scenes/CharacterPipelines.cpp) 收集主网格与附加网格，
依次准备采样、管线布局、各组图形管线与视图资源。
加载期间，[SceneSurfaceDemand](../../src/render/scene_passes/SceneSurfaceDemand.hpp)
对每个网格的材质做一次表面需求汇总，覆盖当前视锥外的材质。

顶点色变体要求材质声明和网格颜色流同时存在。
模板状态、叠加方式和颜色流共同组成模板管线键，单视图上限为 32 组。
带模板附件的视图遇到第 33 组时拒绝构建，诊断所需的额外键仅保留一个。
变体去重仅用于准备管线，透明物体与模板的绘制顺序由提交阶段决定。

[ScenePipelineRegistry](../../src/render/scene_passes/SceneSurfacePipelines.cpp)
复用面向、深度比较和混合设置。
临时采样模块按作用域归还，已创建的管线与布局由待发布的视图持有。
任一组失败时，资源所有者清空待发布视图，后续构建从空状态开始。

## 局部验收

`AzureRender.Pipeline` 验证字符串选择、视图隔离和逆序回滚。
测试执行现有渲染图并记录 NullRhi 指令。
`AzureRender.NullRhiPass` 逐个注入全屏模块创建失败，核对句柄与显存释放。
`AzureRender.NullRhi` 检查移动后的唯一所有权。
`AzureRender.MaterialPipelinePolicy` 验证多网格的表面需求与变体上限。
`AzureRender.ScenePipelineRegistry` 逐个中断两种纹理绑定方式的管线构建并重试。
根构建在目标 `AzureRenderCore` 定义后纳入注册片段。

```cmake
include(src/extensions/RenderPipelineTargets.cmake)
```

## 示例功能

`sample.features` 在注册表中提供 `sample.shadow-clear` 和 `sample.world-sky`。前者向深度附件写入清除值，后者向场景颜色附件绘制天空。两项均通过通道回调录制。缺省组合的绘制命令序列与 `sample` 相同。

显式选择使用 `BuiltinRendererCatalog::createPipeline`，空列表保留颜色清除。

## 功能间的逐视图数据

一次视图通道声明共享一个 `RenderGraphBlackboard`。生产功能用带类型的键发布本次声明的数据，消费功能在同一视图中读取。命令回调按值保存执行所需的数据，资源及通道顺序通过渲染图声明。下一视图或下一帧从空黑板开始。

`AzureRenderFeatures` 编译管线装配、大气、体积云和海面功能。
这些对象纳入 `AzureRenderCore`。
`AzureSceneRenderers` 持有示例功能与内置渲染器目录。
`AzureRender.ViewReflectionHistory` 验证两个视图的反射输出、提交及放弃帧后的历史归属。

## 预览视图配置

编辑器预览描述的 `renderer` 指定注册的管线标识。`sample.features` 默认启用阴影清除与世界天空。`features` 可显式列出两项标识的任意组合，空数组仅保留场景清屏。视图描述报告保存显式选择，编辑器在重建视图和切换着色器时沿用同一工厂。

```json
{"renderer":"sample.features","features":["sample.world-sky"],"extent":[192,128]}
```


## 角色场景通道

角色管线在计算预处理阶段导入骨骼、实例与网格缓冲区，并按视图发布冻结的几何输入。阴影阶段写入级联深度、瓦片深度范围和按物件分配的阴影图集。不透明阶段使用同一份几何输入和阴影结果，生成描边遮罩及屏幕空间反射。

视图雾功能管理体积纹理、参数缓冲区与合成管线。直接录制和渲染图录制共用雾体积的生成逻辑。

每个阶段先声明场景渲染器的通道，再声明该阶段选中的功能。场景渲染器和功能共享本视图的黑板。角色阴影发布后，后续阶段可读取 `character.shadow`。录制回调持有冻结的帧描述与实例快照，设备资源由视图持有至提交围栏完成。

角色材质按可见面方向、材质类别和目标通道创建图形管线。在前台加载的 Vulkan 视图中，独立的不透明特化管线可交给准备线程并行创建。加载线程在所有任务完成后发布资源。需要补充光照、覆盖率或诊断变体的组合由加载线程维护索引。

支持严格浮点运算的设备为普通透明材质创建混合管线时，按本视图所有网格的透明材质确定特化常量。各材质共有的类别和功能位可在编译时确定，类别或功能位有差异时由着色器在绘制时读取。视图的时域采样、覆盖率和节点透明度在运行时取值。
