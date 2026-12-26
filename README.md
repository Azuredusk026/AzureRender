# AzureRender

AzureRender 是以实时渲染与可编程管线为核心的 C++17 引擎。
Windows 编辑器与独立 Player 共用 Vulkan 渲染器与运行时契约。
开发前请先阅读[开发规则](AGENT.md)和[文档总入口](Project/AzureRender/docs/index.md)。

![编辑器工作区与公开探索关卡](Project/AzureRender/portfolio/images/editor/editor_workspace_1920x1080.png)

公开场景由 Release 构建捕获。设备为 RTX 4060 Laptop，分辨率为 1920×1080。
工作区截图使用公开探索资产。精选渲染展示来源见[展示清单](Project/AzureRender/portfolio/portfolio_manifest.json)。

## 从这里开始

| 目标 | 入口 |
| --- | --- |
| 查看研发方向与工作线状态 | [开发总计划](Project/AzureRender/docs/plans/azure-engine-plan.md)与[项目现状](Project/AzureRender/docs/project-status.md) |
| 阅读渲染核心与工作台 | [一帧执行路径](Project/AzureRender/docs/architecture/frame-walkthrough.md)与[渲染管线工作台](Project/AzureRender/docs/architecture/render-workbench.md) |
| 查看首帧与源码审阅证据 | [星轨仪源码审阅](Project/AzureRender/docs/acceptance/render-core/2026-12-20-source-review.md) |
| 独立审阅渲染图与源码包 | [渲染图示例](Project/AzureRender/examples/render-graph/README.md)与[导出源码](Project/AzureRender/docs/development/build-scopes.md#导出渲染源码) |
| 构建、制作与发布项目 | [构建与使用](Project/AzureRender/docs/getting-started.md)、[首个游戏](Project/AzureRender/docs/tutorials/editor-first-game.md)、[发布指南](Project/AzureRender/docs/runtime/game-publishing.md) |
| 查阅历史规划与阶段快照 | [2026-12-26 规划归档](Project/AzureRender/docs/history/2026-12-26-planning/index.md)与[2026-12-20 索引快照](Project/AzureRender/docs/history/2026-12-20-engine-index.md) |

## 当前能力与方向

引擎当前重点聚焦灵活渲染管线、工作台调试、2D 高表现力渲染与通用资产导入编译器。
物理与非目标 3D 动画按需维护。详细限制与待补项见[项目现状](Project/AzureRender/docs/project-status.md)。

| 模块 | 已实现能力 |
| --- | --- |
| 渲染与工作台 | 帧图分组编译、分簇光照、风格化材质、水体介质、节点画布与实时计时对比 |
| 运行时 | ECS、反射、UUID 资产、关卡、Prefab、Lua 数据表、声音、RmlUi 与存档 |
| 编辑器 | 层级、属性、导入、撤销、草稿预设、逐帧预览、运行调试与保存构建 |
| 发布 | 可移动 Windows x64 Player、依赖、许可与 SHA-256 清单 |

## 构建与运行

在 Windows 安装 MSVC、CMake、Ninja、Vulkan SDK 与 vcpkg。
设置工具链路径后，在 `Project/AzureRender` 目录执行以下命令。

```powershell
cd Project/AzureRender
$env:VULKAN_SDK = "C:/VulkanSDK/1.4.350.0"
$env:VCPKG_ROOT = "C:/path/to/vcpkg"
./tools/msvc_env.bat cmake --preset msvc-release
./tools/msvc_env.bat cmake --build --preset msvc-release
./build/ninja-msvc-release/AzureRender.exe --editor-project assets_public/exploration/project.azureproject
```

将 vcpkg 路径替换为本机安装目录。完整参数和环境要求见[构建与使用](Project/AzureRender/docs/getting-started.md)。

## 仓库结构

```text
Project/AzureRender/src/            引擎、编辑器与 Player
Project/AzureRender/shaders/        Vulkan 着色器
Project/AzureRender/assets_public/  公共模型、示例和许可
Project/AzureRender/tests/          契约与回归测试
Project/AzureRender/tools/          构建、导入、审计与验收工具
Project/AzureRender/docs/           文档站、架构规范与阶段证据
Project/AzureRender/portfolio/      精选公共展示及来源清单
.github/workflows/                  构建与文档工作流
```

## 规范与许可

- 开发约束见[AGENT.md](AGENT.md)，文档分层见[文档规范](Project/AzureRender/docs/documentation-standard.md)。
- 历史架构借鉴见[gkNextEngine 评估](Project/AzureRender/docs/research/2026-10-06-gknextengine.md)与[Filament 评估](Project/AzureRender/docs/research/2026-12-20-filament.md)。
- 公开资产使用随附许可，私有素材按本机授权保存。第三方许可见[THIRD_PARTY_NOTICES.md](Project/AzureRender/THIRD_PARTY_NOTICES.md)。
- 在线文档站见[AzureRender 文档](https://azuredusk026.github.io/AzureRender/)。
