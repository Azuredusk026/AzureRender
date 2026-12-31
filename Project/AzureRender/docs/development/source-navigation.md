# 源码导航与检索

本页用于定位当前实现、相关测试和构建目标。
命令在 `Project/AzureRender` 目录执行。
模块契约见[引擎基础](../runtime/engine-foundation.md)。
首次阅读建议跟随[一帧的执行路径](../architecture/frame-walkthrough.md)。
导出来源及校验方式见[渲染源码包](build-scopes.md#导出渲染源码)。

## 目录职责

| 内容 | 目录 | 使用方式 |
| --- | --- | --- |
| 当前实现 | `src/`、`shaders/`、`managed/` | 定位类型、生产调用和着色逻辑 |
| 回归 | [Python 测试](../../tests/python/README.md)、[CTest 登记](../../tests/cmake/Workspace.cmake)和 `tests/` | 查找验证入口和夹具 |
| 资产与项目制作 | [生产命令](../../tools/cli/README.md)、[探索项目生成](../../tools/cli/assets/create_playable_project.py) | 项目生成、动画与材质转换 |
| 仓库与产物维护 | [维护命令](../../tools/cli/README.md#维护)、[检索配置](../../tools/cli/maintenance/code_query_scopes.json) | 依赖检查、工作区检索与产物生命周期 |
| 构建与交付 | [发布命令](../../tools/cli/README.md#发布)、[安装规则](../../cmake/AzureInstallation.cmake) | 构建收据、运行库、工程打包与源码核对 |
| 发布验证与资产转换 | [发布门禁](../../tools/cli/release/run_release_gate.cmake)、[测试注册](../../tests/cmake/GamePackage.cmake)、[贴图转换](../../tools/cli/assets/inject_gltf_textures.js) | 安装清单、候选包、材质来源 |
| 构建与数据契约 | `CMakeLists.txt`、`cmake/`、`schemas/` | 核对目标、依赖和数据格式 |
| 使用与设计说明 | `docs/runtime/`、`docs/tutorials/`、`docs/architecture/` | 理解现行契约和操作 |
| 任务与历史证据 | `docs/plans/`、`docs/acceptance/`、`docs/history/` | 查询范围、来源和实际验收 |
| 构建与本机内容 | `build/`、`showcase/`、`captures/` | 按任务明确的路径查询 |

## 模块定位

下表列出源码入口和主要构建目标。
具体文件归属与依赖以 `CMakeLists.txt` 为准。

| 任务 | 优先目录 | 主要目标 |
| --- | --- | --- |
| 配置、诊断与资源定位 | `src/foundation/`、`src/diagnostics/`、`src/resources/` | `AzureFoundation` |
| 窗口、参数与进程 | `src/platform/` | `AzurePlatform`、`AzureNativeArguments`、`AzureNativeProcess` |
| 开发工具 | [着色器快照](../../src/devtools/ShaderCompileJob.cpp)、[几何生成](../../src/devtools/GeometryProcessCompiler.cpp) | `AzureDevtools`、`AzureGeometryProcess` |
| 渲染机制与设备抽象 | `src/render/`、`src/rhi/`、`shaders/` | `AzureRenderCore`、`AzureGraph`、`AzureRhi` |
| 渲染图与首帧诊断 | [独立示例](../../examples/render-graph/README.md)、[编译器](../../src/render/RenderGraph.cpp)、[导出](../../src/app/RenderGraphReport.cpp) | `AzureGraphExample`、`AzureGraph`、`AzureHostView` |
| 通道事件与帧数据 | [组合管线](../../src/extensions/RenderPipeline.cpp)、[事件排序](../../src/extensions/RenderFeatureSchedule.cpp)、[三层上下文](../architecture/render-view-resources.md)、[标准黑板键](../../src/render/UniversalFrameData.hpp) | `AzureRenderFeatures`、`AzureRenderCore` |
| 体积组件与混合 | [注册](../../src/runtime/VolumeComponents.hpp)、[求值](../../src/runtime/VolumeComponents.cpp)、[设置快照](../../src/render/FeatureSettingsBag.hpp) | `AzureRuntime` |
| 相机来源与顺序 | [输出约定](../architecture/camera-stack.md)、[注册表](../../src/runtime/camera/CameraRegistry.cpp)、[游戏相机](../../src/runtime/camera/GameCameraService.cpp)、[视口](../../src/runtime/camera/ViewportCameraSource.cpp) | `AzureRuntime` |
| 通道分组与快照 | [组编译](../../src/render/graph/RenderGraphGroups.cpp)、[同步契约](../../src/rhi/LocalReadDependency.hpp)、[序列化](../../src/render/RenderGraphJson.cpp) | `AzureGraph`、`AzureRhiContracts`、`AzureRenderCore` |
| 渲染管线工作台 | [帧采集](../../src/app/EditorFrontendTelemetry.cpp)、[图面板](../../src/editor/panels/RenderGraphPanel.cpp)、[节点画布](../../src/ui/NodeGraphCanvas.hpp) | `AzureRenderHost`、`AzureEditor`、`AzureUi` |
| 项目插件与工作区 | [注册与释放](../../src/editor/plugins/EditorPlugins.cpp)、[叙事入口](../../src/plugins/narrative/NarrativePlugin.cpp)、[工作区](../../src/plugins/narrative/panels/NarrativeWorkspace.hpp) | `AzureEditor`、`AzureNarrativeEditor` |
| 文档级预览 | [逐帧动画](../../src/editor/animation/AnimationPreviewService.cpp)、[外观草稿](../../src/editor/workbench/WorkbenchPresetService.cpp)、[编辑历史](../../src/editor/commands/EditService.cpp) | `AzureEditor` |
| 帧录制输入 | [屏幕效果](../../src/runtime/ScreenEffects.cpp)、[演示时间表](../../src/app/TechnicalSequence.hpp)、[调试文字](../../src/app/HudGeometry.cpp) | `AzureRuntime`、`AzureHostOptions`、`AzureHostView` |
| 场景渲染与注册 | `src/scenes/` | `AzureSceneRenderers` |
| 角色生命周期 | [入口](../../src/scenes/CharacterSceneRenderer.cpp)、[加载](../../src/scenes/CharacterLoad.cpp)、[回收](../../src/scenes/CharacterResources.cpp) | `AzureSceneRenderers` |
| 帧数据与实例 | [视图](../../src/scenes/CharacterFrame.cpp)、[实例](../../src/scenes/CharacterInstances.cpp)、[光照](../../src/scenes/CharacterLighting.cpp) | `AzureSceneRenderers` |
| 渲染图与命令 | [通道](../../src/scenes/CharacterGraph.cpp)、[录制](../../src/scenes/CharacterRecording.cpp)、[绘制](../../src/scenes/CharacterDraws.cpp) | `AzureSceneRenderers` |
| 实例与间接绘制 | [分段](../../src/scene/RenderBatching.hpp)、[快照](../../src/render/SceneInstanceSnapshot.hpp)、[命令分组](../../src/render/IndexedIndirect.hpp) | `AzureRenderCore`、`AzureSceneRenderers` |
| 计算管线 | [程序与调度](../../src/render/ComputePass.cpp)、[深度金字塔](../../src/render/DepthPyramid.cpp)、[遮挡剔除](../../src/render/GpuConservativeOcclusion.cpp) | `AzureRenderCore` |
| 灯光分配与材质响应 | [接收区间](../../src/render/ClusteredLightGrid.hpp)、[视图上传](../../src/scenes/CharacterLighting.cpp)、[粗糙度](../../shaders/material_roughness.glsl) | `AzureSceneRenderers`、`AzureRenderShaders` |
| 角色视图与表面管线 | [场景装配](../../src/scenes/CharacterPipelines.cpp)、[材质需求](../../src/render/scene_passes/SceneSurfaceDemand.cpp)、[管线创建](../../src/render/scene_passes/SceneSurfacePipelines.cpp) | `AzureSceneRenderers`、`AzureRenderCore` |
| 模型与材质数据 | `src/assets/` | `AzureAssets` |
| 资源转换与编解码 | `src/assets/AssetTargets.cmake` | `AzureAssetFormats`、`AzureImageCodec`、`AzureAudioCodec` |
| 世界、场景文档与材质文档 | `src/runtime/`、`src/ecs/` | `AzureRuntime` |
| 共享机制与项目规则 | [装配入口](../../src/gameplay/ProjectModule.hpp)、[探索示例](../../examples/exploration/README.md)、[纯渲染示例](../../examples/render-only/RenderOnlyModule.cpp) | `AzureGameplay`、`AzureExploration`、`AzureRenderOnly` |
| 选择项目系统、模板与脚本 | [应用装配](../../src/app/ProjectRuntimeAssembly.cpp) | `AzureProjectRuntime` |
| 固定步与可选服务 | [调度](../../src/runtime/GameRuntime.cpp)、[服务注册表](../../src/runtime/RuntimeServiceRegistry.hpp)、[生命周期](../architecture/runtime-services.md) | `AzureRuntime` |
| 类型注册 | `src/reflection/` | `AzureReflection` |
| 组件注册与校验 | [注册表](../../src/runtime/ComponentRegistry.cpp)、[运行时装配](../../src/runtime/RuntimeComponentRegistry.cpp)、[渲染组件](../../src/runtime/RenderComponentRegistration.cpp) | `AzureRuntime` |
| 项目组件与存档 | [生成器](../../tools/metagen/main.cpp)、[安装协议](../runtime/reflection.md)、[探索组件](../../examples/exploration/ExplorationComponents.hpp) | `AzureMetaGen`、`AzureExploration` |
| 脚本服务与后端 | `src/scripting/` | `AzureScriptingHost`、`AzureLuaScripting` |
| 编辑器与公共界面 | `src/editor/`、`src/ui/` | `AzureEditor`、`AzureUi` |
| 应用装配与帧循环 | `src/app/`、`src/player/` | `AzureRenderHost`、`AzurePlayerHost` |
| 自动验证服务 | `src/validation/` | `AzureValidation` |
| 历史项目工具 | [归档索引](../../archive/README.md)、[独立运行](../../archive/run.py) | 原生资产分析与房间复验 |
| 工具输入与公共夹具 | [夹具索引](../../tools/fixtures/README.md)、[通信](../../tools/validation_endpoint.py) | 项目生成、运行验证、渲染实验 |
| 工具职责与导入器 | [分区索引](../../tools/README.md)、[Unity 导入](../../tools/importers/unity/README.md) | 定位命令、导入器、回归和冻结资料 |

## 宿主构建与运行入口

查找相机输入时，从[视口导航](../../src/app/view/ViewNavigation.cpp)区分编辑视口和运行时相机。
[展示控制](../../src/app/view/InspectionControls.cpp)持有采集章节和机位策略。
[按键映射](../../src/app/view/InspectionKeys.cpp)处理连续微调与单次请求。
[面板文本](../../src/app/view/InspectionPanel.hpp)读取已回收帧的统计。
[视图控制测试](../../src/app/tests/InspectionTests.cpp)覆盖构图、按键与章节边界。

编辑器可执行文件由 `AzureRender` 目标生成。
`AzureEditor` 是供宿主链接的静态库。
叙事工具由应用组合入口按[项目插件清单](../architecture/editor-plugins.md)装配。
修改共享代码或材质契约后，构建实际运行的宿主。
Player 与编辑器分别核对程序和着色器指纹。

```powershell
.\tools\msvc_env.bat cmake --build --preset msvc-release --target AzureRender AzurePlayer AzureGameLauncher -j 3
.\tools\msvc_env.bat cmake --build --preset msvc-debug --target AzureRender AzurePlayer AzureGameLauncher -j 3
```

安装包核对构建目录与安装目录的文件哈希。
编辑器还需执行材质加载、保存与重开。
发布包需在移动目录后独立运行。
源码版本与实际宿主版本分别记录。

日常短检的目标选择及产物收据见[构建范围](build-scopes.md)。

## 检索顺序

`tools/code_query.py` 提供有界查询。
默认范围为 `src/`、`shaders/` 和 `managed/`。
结果上限为 20 项及 12,000 个 Unicode 字符。
字符预算覆盖完整 JSON 与末尾换行。

```powershell
python tools/code_query.py search RenderGraph --module src/render --json
python tools/code_query.py read src/render/RenderGraph.hpp --start 1 --lines 80 --json
python tools/code_query.py search MaterialDocument --scope tests --json
```

`--scope` 选择生产、测试、工具、说明、证据或计划。
对应值为 `source`、`tests`、`tools`、`docs`、`evidence`、`plans`。
查阅冻结的项目工具时使用 `--scope archive`。
`--module` 在该范围内指定子目录。
`private` 与 `artifacts` 范围支持明确文件路径的读取。

查询包含未跟踪且符合 Git 忽略规则的源码。
单文件快照上限为 4 MiB。
结果包含当前文件 SHA-256，截断带有明确提示。
超长行使用 `partialLine` 标记。

`--max-chars` 可在 700 至 12,000 之间设置。
`--timeout` 默认十秒，上限三十秒。
退出码零表示命中，一表示空结果，二表示执行错误。
目录联接与越界路径按错误处理。

1. 按模块定位表选择目录。
2. 用文件名或符号找出候选文件。
3. 读取声明、相关函数和调用位置。
4. 在 `tests/` 与 `tools/` 中查找验证入口。
5. 根据问题进入设计说明或指定验收目录。

查找材质文档相关文件：

```powershell
rg --files src tests -g '*MaterialDocument*'
```

检索渲染图在生产代码中的使用：

```powershell
rg -n -F 'RenderGraph' src/render src/rhi src/scenes
```

核对对应测试的构建入口：

```powershell
rg -n -F 'RenderGraphTests' CMakeLists.txt
```

检索结果先查看文件名与行号。
需要实现细节时，再读取相关函数与邻近上下文。
结果被截断时，应缩小目录或补充符号。
错误和空结果分别判断。

## 按需符号地图

安装固定版本的语法解析依赖：

```powershell
python -m pip install --only-binary=:all: --target build/qa-python/code-intelligence -r tools/requirements-code-intelligence.txt
python tools/code_query.py symbols RenderGraph --json --timeout 30
python tools/code_query.py map RenderGraph --module src/render --depth 1 --json
```

`symbols` 按名称返回类型、别名、函数及签名。
默认返回八项，`--limit` 上限为二十。
`map` 返回定义文件和本地包含关系的邻接文件。
默认返回五个文件，每个文件至多四项符号。

地图深度为零至二，结果共享完整响应预算。
名称已知时使用 `symbols`，明确文本使用 `search`。
需要理解文件关系时再读取地图。
首次索引可使用三十秒期限。

索引支持 C/C++、Python 与 C#。
着色器采用 C++ 兼容语法近似提取。
`syntaxErrors` 标记语法恢复，相关结果需读取源码核对。
Lua 等未覆盖文件通过文本检索定位。

缓存位于 `build/code-intelligence/`。
查询逐文件重新核对内容哈希，复用有效的解析结果。
同长度、同修改时间的内容变化仍触发更新。
解析器版本和提取实现变化会使缓存更新。

目录边界、未跟踪源码和删除重命名共用查询契约。
索引字段记录指纹、解析数量、覆盖范围和后端版本。
宏、重载匹配和真实调用关系由编译器语义决定。
当前地图的 `precision` 为 `syntax`。

依赖版本、来源与许可见[依赖记录](code-intelligence-dependencies.json)。
原生依赖不可用时，工具报告安装入口。
文本检索与文件读取可独立运行。

## 证据与索引边界
历史源码快照用于解释对应候选的验证结果。
当前实现从 `src/` 等生产目录定位。
证据检索按阶段、日期或报告给出的路径展开。
私有素材与本机参考输入按任务范围访问。

源码导航描述模块职责。
行号与符号位置通过当前文件查询。
后续代码索引需记录来源指纹与输出预算。
索引结果用于定位，修改依据来自当前源码。

目录规模和实装建议见[结构与检索优化计划](../plans/2026-10-26-repository-structure-and-retrieval.md)。
产物保留与清理见[产物管理](artifact-retention.md)。
证据盘点、归档与恢复见[操作说明](evidence-operations.md)。

## 仓库结构审计

`tools/audit_repository.py` 按 Git 工作区根目录审计。
`--source` 可指定仓库或其子目录。
文档、跟踪状态及忽略规则共用同一根目录。
结果记录于调用方指定的输出文件。
