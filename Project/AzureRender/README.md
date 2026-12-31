# AzureRender

AzureRender 是面向 Windows x64 的 Vulkan 渲染与创作引擎。
编辑器和独立 Player 共用运行时、渲染管线与项目格式。
编辑器按项目装配工具，Player 只加载运行所需的模块。

[文档总入口](docs/index.md) · [项目现状](docs/project-status.md) · [变更记录](CHANGELOG.md) · [开发总计划](docs/plans/azure-engine-plan.md)

## 选择入口

| 目标 | 操作 |
| --- | --- |
| 从独立源码开发 | 使用 `clean-engine` 导出目录或 ZIP，按包内 `BUILD-CLEAN.md` 安装依赖和构建 |
| 学习帧图 | 运行[无设备示例](examples/render-graph/README.md)，或打开[图查看器](examples/render-graph/inspect.html) |
| 扩展渲染 | 跟随[一帧的执行路径](docs/architecture/frame-walkthrough.md)，查看[管线事件](docs/architecture/render-pipeline.md#视图生命周期)、[相机栈](docs/architecture/camera-stack.md)和[体积组件](docs/architecture/volume-components.md) |
| 制作项目 | 从[项目中心](docs/tutorials/project-center.md)新建工程，按[插件契约](docs/architecture/editor-plugins.md)选择工具 |
| 发布游戏 | 在已安装的编辑器使用[构建与试玩](docs/runtime/game-publishing.md#构建游戏) |
| 只审阅渲染实现 | 使用[渲染源码包](docs/development/build-scopes.md#导出渲染源码)及[星轨仪](examples/render-only/README.md) |

## 导出纯净源码

从本目录执行。工具只读取指定提交中的白名单输入。
输出目录和同名 ZIP 都须使用新路径。两份产物带有同一份 `MANIFEST.json`。

```powershell
$rev = git rev-parse HEAD
$pkg = "dist/AzureRender-Source-Clean"
python -B tools/package_source_review.py --profile clean-engine --revision $rev --output $pkg
python -B tools/package_source_review.py --profile clean-engine --revision $rev --verify $pkg
python -B tools/package_source_review.py --profile clean-engine --revision $rev --verify "$pkg.zip"
```

清单记录提交、逐文件 SHA-256 和各级目录统计。
首次解压后先核对清单，再在独立目录构建。
[导出与审计说明](docs/acceptance/release/2026-12-31-engine-audit.md)列出模板、许可和检查范围。
[发行验收](docs/acceptance/release/2026-12-31-clean-source-release.md)记录具体提交、文件摘要、独立构建、窗口操作和启动计时。

## 启动 Studio

在 `dist/AzureRender-Studio/` 双击 `Start-Studio.cmd`，从项目中心新建「夜航信标」。
安装版随附 Unity 导入所需的 Python 环境与 CoreCLR 9.0.22。应用退出后保留系统环境。
常规材质编辑使用烘焙贴图。使用动态材质图时，安装含 `glslc` 的 Vulkan SDK，
将启用 `material-graph` 的工程文件拖到 `Start-Material-Preview.cmd`。

纯净源码默认构建使用 Lua。另行启用托管脚本时，按
[绑定工程](managed/EngineBindings/AzureEngineBindings.csproj)指定的版本准备 .NET 9.0.22 运行时。
`DOTNET_ROOT` 指向含 `host/fxr` 和 `shared/Microsoft.NETCore.App/9.0.22` 的目录。

## 构建编辑器

完整工作区使用 Visual Studio 2022 C++、CMake、Ninja、Vulkan SDK、Python 和 vcpkg。
安装方法见[构建与使用](docs/getting-started.md)。首次配置需要还原依赖。

```powershell
.\tools\msvc_env.bat cmake --preset msvc-release -DVCPKG_MANIFEST_INSTALL=ON
.\tools\msvc_env.bat cmake --build --preset msvc-release --target AzureRender AzurePlayer AzureGameLauncher --parallel 4
.\build\ninja-msvc-release\AzureRender.exe
```

项目中心可以新建场景或打开工程。按 `Ctrl+K` 搜索命令、对象和资源。
`Ctrl+S` 保存场景。界面、动画图与混音预设在各自面板保存。
[编辑器交互验收](tests/python/editor-experience.md)说明输入回放的范围。

## 当前可用能力

管线采用 URP 风格的功能注册与事件调度。
RenderGraph 根据资源依赖排列通道，Vulkan 后端提交工作。
[管线工作台](docs/architecture/render-workbench.md)可检查资源、计时与预设。

应用校验磁盘中的 PSO 缓存，支持按帧预热纹理。
开发进程可选择启用着色器与材质热重载。
[性能与热载记录](tests/PerformanceAndReload.md)列出适用路径和限制。

[叙事](examples/narrative/README.md)、[界面](src/plugins/ui_editor/README.md)、
[Unity 导入](src/plugins/unity_import/README.md)、[动画图](src/plugins/animator_graph/README.md)和[混音](src/plugins/audio_mixer/README.md)通过编译期工厂注册。
工程的 `plugins` 数组决定实际启用项。
[粒子编辑器](src/plugins/vfx_editor/README.md)使用 `AzureVfxEditor` 工厂与 `vfx-editor` 项目标识。
[材质节点图](src/plugins/material_graph/README.md)使用 `AzureMaterialGraphEditor` 和 `material-graph`。
主仓库默认编译前五个工厂。纯净源码的默认构建还包括粒子和材质图，七个工厂均可按工程启用。

可从[夜航信标](examples/studio-starter/README.md)体验叙事、界面、双层动画和混音的配合。
按空格接听，选择航线，输入三次脉冲后发送。
纯净源码中的同名模板保留玩法与混音预设，移除音轨和播放动作。

## 工程与证据

开发前阅读[协作规则](../../AGENT.md)、[源码导航](docs/development/source-navigation.md)与[产物管理](docs/development/artifact-retention.md)。
本机共享工作区的构建和回归按[协作与验收](docs/development-workflow.md)调度。
公共资源与许可见[第三方说明](THIRD_PARTY_NOTICES.md)。项目素材按各自授权范围使用。
