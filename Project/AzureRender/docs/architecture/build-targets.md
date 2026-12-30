# 构建目标与资源格式

## 构建入口

[根工程](../../CMakeLists.txt)选择项目模块、工具、测试和安装范围。
公共模块以 CMake 目标表达依赖。具体项目在装配宿主前确定。

| 维护内容 | 入口 |
| --- | --- |
| 工具链、第三方库与 Windows 清单 | [AzureDependencies.cmake](../../cmake/AzureDependencies.cmake) |
| 公共接口快照与验收发现 | [AzureContracts.cmake](../../cmake/AzureContracts.cmake) |
| 运行库、着色程序和资源工具 | [AzureEngine.cmake](../../cmake/AzureEngine.cmake) |
| 前端、播放器与编辑宿主 | [ApplicationTargets.cmake](../../src/app/cmake/ApplicationTargets.cmake) |
| 编辑器面板和项目工作区 | [EditorTargets.cmake](../../src/editor/EditorTargets.cmake) |
| 集成测试与专项测试入口 | [Workspace.cmake](../../tests/cmake/Workspace.cmake) |
| 安装目录、运行依赖与分发元数据 | [AzureInstallation.cmake](../../cmake/AzureInstallation.cmake) |

编译警告、版本和调试宏通过 `AzureBuildOptions` 传递。
修改依赖后，先核对目标的源文件和编译参数，再核对链接与安装结果。

[依赖检查](../../tools/cli/maintenance/check_module_boundaries.py)同时读取源码引用和 CMake 的目标依赖图。
CMake 3.27 及以上版本通过 [cmake_file_api](https://cmake.org/cmake/help/latest/command/cmake_file_api.html)在首次配置时请求目标图。
使用较早版本时，首次配置生成查询文件，再执行一次配置来取得结果。
验证入口为 `AzureEngine.ModuleBoundaries`。

复用 `src/main.cpp` 的测试宿主通过 `azure_editor_application` 组装。
每个宿主分别调用 `azure_link_plugins` 生成编辑器和运行时目录。
[组件注册宿主](../../tests/cmake/RuntimeAndTools.cmake)用空目录隔离可选插件。
它通过[独立组件](../../tests/RegisterHostExtension.cpp)核对编辑、保存重开和运行恢复。

[分层路径缓存](../../src/animation/LayerPathCache.hpp)由 `AzureAssets` 中的动画混合实现。
场景渲染器通过姿态数据使用该缓存。
姿态后处理栈仍属于 `AzureRuntime`，依赖边界由[独立夹具](../../tests/python/test_module_boundaries.py)核对。

[源码审阅包](../development/build-scopes.md#导出渲染源码)复用库、宿主和渲染测试。
它的根工程选择 `AzureRenderOnly`，省略探索玩法和独立的黑洞示例。
场景目录、着色声明和检查范围随同一个构建开关切换。

## 链接入口

依赖方向从使用方指向能力提供方。
纯数据处理、通道实现、场景装配分别选择下表中的入口。

| 使用场景 | 链接目标 | 职责与范围 |
| --- | --- | --- |
| 读图与声音解码 | `AzureImageCodec`、`AzureAudioCodec` | 调用方持有输入和结果。每次解码独立管理缓冲区与取消状态 |
| 模型与材质 | `AzureAssets` | 持有 glTF、材质、几何与姿态数据。采样器使用 Vulkan 值类型 |
| 格式转换 | `AzureAssetFormats` | 注册导入导出适配器，管理暂存和发布。独立工具另用 `AzureNativeArguments` 读取路径 |
| 设备与图调度 | `AzureRhi`、`AzureGraph` | 分别提供设备命令与分配器、渲染图与瞬态资源池 |
| 通道与视图 | `AzureRenderCore` | 使用图调度、资源数据和场景设置。提供管线、通道与逐视图资源 |
| 场景渲染器 | `AzureSceneRenderers` | 组合角色、路径追踪、黑洞与示例场景，集中注册渲染器 |
| 项目装配 | `AzureProjectRuntime` | 向两个宿主提供系统、脚本和模板选择。通过[项目入口](../../src/gameplay/ProjectModule.hpp)调用根工程指定的模块 |
| 项目实现 | `AzureExploration` 或 `AzureRenderOnly` | 每个宿主链接一个实现。[探索项目](../../examples/exploration/README.md)安装任务组件与交互策略。[纯渲染项目](../../examples/render-only/RenderOnlyModule.cpp)使用核心组件与空调度 |
| 共享宿主 | `AzureRenderEngine` | 装配项目、渲染器和帧循环。复用命令行、验证和视图服务 |
| 编辑与运行 | `AzureRenderHost`、`AzurePlayerHost` | 分别提供编辑器和 Player 前端。编辑器服务只进入编辑宿主 |
| 工具进程 | `AzureNativeProcess` | 管理参数、管道、任务对象和进程退出 |
| 预览编译 | `AzureDevtools`、`AzureGeometryProcess` | 分别装配着色器重载和几何编译。可独立链接 |

资源目标在 `src/assets/AssetTargets.cmake` 声明。
CPU 数学位于 `src/foundation/LinearMath.hpp`。
材质采样使用 `src/rhi/SamplerDesc.hpp` 中的参数。
`AzureSceneSettings` 提供可序列化的场景选项，读取配置无需实例化渲染器。

项目组件的注解输入和生成头由项目目标持有。
生成器将[探索组件](../../examples/exploration/ExplorationComponents.hpp)直接绑定到宿主注册表。
引擎目标只生成通用类型，注册顺序见[反射与序列化](../runtime/reflection.md)。

宿主按视图创建渲染器，在受控的录制线程访问设备。
销毁前完成已提交帧并退役相应资源。
任务取消、初始化失败或关闭时，由持有者释放临时数据。
[宿主与视图执行](host-view-execution.md)说明录制与关闭顺序。

## 工具进程

[启动入口](../../src/platform/WindowsProcess.hpp)只持有目标进程、任务对象和所需的管道。
Windows 创建进程后先将其纳入任务对象，再启动主线程。
加入失败时结束尚未运行的进程。取消或超时时，任务对象覆盖整个子进程树。

[编译任务](../../src/platform/ProcessRunner.cpp)使用合并输出，按字节上限读取诊断。
主进程退出后，调用者读完剩余输出再取得退出码。
[双向请求](../../src/ai/ModelProcess.cpp)独立发送和接收消息，额外线程在阻塞写入期间守候截止时间。
会话关闭时先结束监视线程，再关闭输入并等待进程退出。

热重载只链接构建选项、进程服务、线程和 JSON 库。
在已配置的构建目录中，单独构建 `AzureHotReloadTests` 即可检查真实编译与候选切换。
完整清单核对还需要常规着色程序。项目配置仍需满足根工程的依赖检查。

## 资源格式与截图

资源格式测试由 `cmake/AzureAssetFormatTests.cmake` 注册。`BUILD_TESTING` 开启时，CTest 提供格式注册、模型、图像、纹理容器和编辑器纹理导出五项检查。编辑器检查通过真实界面导出 DDS 与 KTX2，并使用含中文和表情符号的目录。

`AzureStbImageWriter` 编译第三方 PNG 写入器。Windows 的 MSVC Debug 构建对这个对象启用优化，维持逐帧截图和交互回放的时间预算。调用者及资产加载器使用各自构建配置的调试选项。

## 着色器编译与热重载

[着色热重载编译配置](../development/shader-hot-reload.md)说明变体派生和完整清单。
测试专用程序由测试构建持有，安装与热重载取运行时清单。

`cmake/AzureShaderPrograms.cmake` 使用同一项程序声明生成 GLSL 的编译命令和热重载清单。程序声明包括源码、输出名、变体宏和编译目标环境。

编译器生成的依赖文件记录该变体实际使用的包含文件。修改包含文件后，增量构建只重编译受影响的程序。HLSL 程序沿用其 DXC 参数和清单项。

`AzureRender.ShaderCatalogCompilation` 使用热重载清单重新编译全部程序并逐项比较字节。`AzureRender.ShaderCompilerContract`、`AzureRender.HotReload` 和 `AzureEditor.ShaderReloadHost` 覆盖编译器、运行时切换及编辑器入口。

## 历史证据校验

`AzureEngine.EvolutionCoverage` 读取阶段清单，逐文件校验归档摘要，并从 Git 历史验证当时的实现输入。F4 归档的布局和脚本保留原始换行。R8 与 G11 清单列出的设备能力报告按原始字节随仓库分发。

`AzureTools.EvolutionCoverage` 在受管临时目录中创建测试文件和独立的 Git 对象库，写入真实提交，验证篡改、历史换行和证据路径检查。

完整历史清单包含 Slang 模块、CoreCLR 和 NativeAOT 的可选用例。Windows 集成构建先从同一源码配置一个启用 `AZURE_ENABLE_SHADER_MODULE_PROTOTYPE` 与 `AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE` 的 Release 构建目录。

发布配置可通过 `AZURE_EVOLUTION_COVERAGE_BUILD_DIR` 指向该目录供 CTest 枚举完整注册项。两个配置分别执行实际启用的测试。该路径省略时，覆盖检查读取当前构建目录。

## 模块边界校验

`AzureEngine.ModuleBoundaries` 读取 CMake File API。
检查范围包括目标依赖、源码归属与本地头文件的传递引用。
`AzureEngine.ModuleBoundaryFixtures` 用反例验证越层链接、源码错放与间接包含。
新增目标时在 `tools/cli/maintenance/check_module_boundaries.py` 登记直接依赖与文件归属。

测试链接待验证的生产库。
例如录制测试通过 `AzureRhi` 获取 `NullRhi`，按用例创建独立实例。
检查器会报告被多个目标重复编译的渲染与资源实现。

`AzureRender.ResourceLocator` 在测试目录使用安装布局与本配置的构建元数据。
两个项目各自使用项目下的 `.azure/cache`。
`AzureRender.VulkanPipelineCache` 在开发目录核验共享缓存。

设备、图调度、渲染核心和场景实现分别维护源码清单。

- `src/rhi/CMakeLists.txt`
- `src/render/graph/CMakeLists.txt`
- `src/render/RenderCoreSources.cmake`
- `src/scenes/SceneRendererTargets.cmake`

专项测试由 `tests/cmake/` 中的清单在根工程内注册。
命令、资源路径和测试编号沿用根工程的配置上下文。
