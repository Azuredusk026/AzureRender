# 构建目标与资源格式

`AzureRhi` 编译设备命令、图像视图和分配器。`AzureGraph` 编译渲染图和瞬态资源池。两者分别生成可独立链接的静态库。`AzureGraph` 公开链接 `AzureRhi`，`AzureRenderCore` 通过这两个目标使用设备与图调度能力。编辑器和 Player 通过各自的宿主目标链接共享视图及验证服务。

资源格式测试由 `cmake/AzureAssetFormatTests.cmake` 注册。`BUILD_TESTING` 开启时，CTest 提供格式注册、模型、图像、纹理容器和编辑器纹理导出五项检查。编辑器检查通过真实界面导出 DDS 与 KTX2，并使用含中文和表情符号的目录。

`AzureStbImageWriter` 编译第三方 PNG 写入器。Windows 的 MSVC Debug 构建对这个对象启用优化，维持逐帧截图和交互回放的时间预算。调用者及资产加载器使用各自构建配置的调试选项。

## 着色器编译与热重载

`cmake/AzureShaderPrograms.cmake` 使用同一项程序声明生成 GLSL 的编译命令和热重载清单。程序声明包括源码、输出名、变体宏和编译目标环境。编译器生成的依赖文件记录该变体实际使用的包含文件。修改包含文件后，增量构建只重编译受影响的程序。HLSL 程序沿用其 DXC 参数和清单项。

`AzureRender.ShaderCatalogCompilation` 使用热重载清单重新编译全部程序并逐项比较字节。`AzureRender.ShaderCompilerContract`、`AzureRender.HotReload` 和 `AzureEditor.ShaderReloadHost` 覆盖编译器、运行时切换及编辑器入口。

## 历史证据校验

`AzureEngine.EvolutionCoverage` 读取阶段清单，逐文件校验归档摘要，并从 Git 历史验证当时的实现输入。F4 归档的布局和脚本保留原始换行。R8 与 G11 清单列出的设备能力报告按原始字节随仓库分发。

`AzureTools.EvolutionCoverage` 在受管临时目录中创建测试文件和独立的 Git 对象库，写入真实提交，验证篡改、历史换行和证据路径检查。

完整历史清单包含 Slang 模块、CoreCLR 和 NativeAOT 的可选用例。Windows 集成构建先从同一源码配置一个启用 `AZURE_ENABLE_SHADER_MODULE_PROTOTYPE` 与 `AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE` 的 Release 构建目录。发布配置可通过 `AZURE_EVOLUTION_COVERAGE_BUILD_DIR` 指向该目录供 CTest 枚举完整注册项。两个配置分别执行实际启用的测试。该路径省略时，覆盖检查读取当前构建目录。

模块边界检查读取 CMake 的目标模型，同时检查 `AzureRhi`、`AzureGraph` 和 `AzureRenderFeatures` 的实际链接边与本地头文件。三个对象目标遵守 `AzureRenderCore` 的公共依赖约束。项目运行时通过服务接口使用本地媒体，原生文件选择由宿主链接。

设备、图调度和渲染核心源文件清单分别位于 `src/rhi/CMakeLists.txt`、`src/render/graph/CMakeLists.txt` 和 `src/render/RenderCoreSources.cmake`。专项测试由 `tests/cmake/` 中的清单在根工程内注册，命令、资源路径和测试编号沿用根工程的配置上下文。
