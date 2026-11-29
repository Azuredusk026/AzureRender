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

## 局部验收

`AzureRender.Pipeline` 验证字符串选择、视图隔离和逆序回滚。
测试执行现有渲染图并记录 NullRhi 指令。
根构建在目标 `AzureRenderCore` 定义后纳入注册片段。

```cmake
include(src/extensions/RenderPipelineTargets.cmake)
```

## 示例功能

`sample.features` 在注册表中提供 `sample.shadow-clear` 和 `sample.world-sky`。前者向深度附件写入清除值，后者向场景颜色附件绘制天空。两项均通过通道回调录制。缺省组合的绘制命令序列与 `sample` 相同。显式选择使用 `BuiltinRendererCatalog::createPipeline`，空列表保留颜色清除。

## 功能间的逐视图数据

一次视图通道声明共享一个 `RenderGraphBlackboard`。生产功能用带类型的键发布本次声明的数据，消费功能在同一视图中读取。命令回调按值保存执行所需的数据，资源及通道顺序通过渲染图声明。下一视图或下一帧从空黑板开始。

`AzureRenderFeatures` 编译管线装配和示例功能，其对象纳入 SDK 的 `AzureRenderCore` 库。`AzureRender.ViewReflectionHistory` 验证两个视图的反射输出、提交及放弃帧后的历史归属。

## 预览视图配置

编辑器预览描述的 `renderer` 指定注册的管线标识。`sample.features` 默认启用阴影清除与世界天空。`features` 可显式列出两项标识的任意组合，空数组仅保留场景清屏。视图描述报告保存显式选择，编辑器在重建视图和切换着色器时沿用同一工厂。

```json
{"renderer":"sample.features","features":["sample.world-sky"],"extent":[192,128]}
```


## 角色场景通道

角色管线在计算预处理阶段导入骨骼、实例与网格缓冲区，并按视图发布冻结的几何输入。阴影阶段写入级联深度、瓦片深度范围和按物件分配的阴影图集。不透明阶段使用同一份几何输入和阴影结果，生成描边遮罩及屏幕空间反射。视图雾功能管理体积纹理、参数缓冲区与合成管线。直接录制和渲染图录制共用雾体积的生成逻辑。

每个阶段先声明场景渲染器的通道，再声明该阶段选中的功能。场景渲染器和功能共享本视图的黑板。角色阴影发布后，后续阶段可读取 `character.shadow`。录制回调持有冻结的帧描述与实例快照，设备资源由视图持有至提交围栏完成。
