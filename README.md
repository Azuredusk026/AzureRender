# AzureRender

AzureRender 是以实时渲染为核心的 C++17 引擎。
Windows 编辑器与独立 Player 共用 Vulkan 渲染器。
从[星轨仪首帧](Project/AzureRender/docs/acceptance/render-core/2026-12-20-source-review.md)可以核对着色、资源依赖与提交顺序。
公开探索关卡独立提供任务、切关与重开规则。

![编辑器工作区与公开探索关卡](Project/AzureRender/portfolio/images/editor/editor_workspace_1920x1080.png)

公开场景由 Release 构建捕获。设备为 RTX 4060 Laptop，分辨率为 1920×1080。编辑器与探索场景采用 100 实体负载。

工作区截图使用公开探索资产。操作说明见[关卡制作教程](Project/AzureRender/docs/tutorials/editor-first-game.md)。精选渲染展示的来源见[展示清单](Project/AzureRender/portfolio/portfolio_manifest.json)。

## 从这里开始

| 目标 | 入口 |
| --- | --- |
| 阅读渲染核心 | [一帧的执行路径](Project/AzureRender/docs/architecture/frame-walkthrough.md) · [独立渲染图](Project/AzureRender/examples/render-graph/README.md) |
| 单独构建与复核引擎 | [导出渲染源码](Project/AzureRender/docs/development/build-scopes.md#导出渲染源码) · [实施计划与验证范围](Project/AzureRender/docs/plans/2026-12-20-render-core.md) |
| 最终交付目标与阶段状态 | [开发总计划](Project/AzureRender/docs/plans/azure-engine-plan.md) |
| 运行完整原生场景与角色 | [完整场景显示与操控](Project/AzureRender/docs/tutorials/restored-native-scene.md) |
| 本机完整场景独立候选 | [保存迁移与独立运行](Project/AzureRender/docs/acceptance/recovery/full-scene-delivery.md) |
| 本机环境与后续开发顺序 | [环境恢复与开发计划](Project/AzureRender/docs/plans/2026-10-30-development-recovery.md) |
| 重装或迁移后恢复开发 | [重装恢复交接](Project/AzureRender/docs/plans/2026-10-29-reinstall-handoff.md) |
| 运行公开演示 | [第三人称探索关卡](Project/AzureRender/docs/runtime/exploration-gameplay.md) |
| 构建编辑器与 Player | [构建与使用](Project/AzureRender/docs/getting-started.md) |
| 学习关卡制作 | [从空关卡制作并发布游戏](Project/AzureRender/docs/tutorials/editor-first-game.md) |
| 构建独立游戏包 | [Windows 游戏发布](Project/AzureRender/docs/runtime/game-publishing.md) |

## 当前能力

脚本服务使用统一绑定描述与对象身份守卫。
Lua 为默认后端，CoreCLR 与 NativeAOT 为可选原型。
范围与部署见[脚本服务](Project/AzureRender/docs/runtime/script-services.md)。

| 模块 | 已实现能力 |
| --- | --- |
| 渲染 | glTF 材质、独立蒙皮、光照、级联阴影、透明、描边与黑洞场景 |
| 运行时 | ECS、反射、UUID 资产、关卡、Prefab、Jolt、Lua、声音与 RmlUi |
| 编辑器 | 层级、属性、导入、撤销、预览、运行调试、保存与构建 |
| 发布 | 可移动 Windows x64 Player、依赖、许可与 SHA-256 清单 |

## 构建与运行

在 Windows 安装 MSVC、CMake、Ninja、Vulkan SDK 与 vcpkg。设置工具链路径后，在工程目录执行以下命令。

```powershell
cd Project/AzureRender
$env:VULKAN_SDK = "C:/VulkanSDK/1.4.350.0"
$env:VCPKG_ROOT = "C:/path/to/vcpkg"
./tools/msvc_env.bat cmake --preset msvc-release
./tools/msvc_env.bat cmake --build --preset msvc-release
./build/ninja-msvc-release/AzureRender.exe --editor-project assets_public/exploration/project.azureproject
```

将 vcpkg 路径替换为本机安装目录。制作项目时将公开示例复制到可写工作目录。完整参数和环境要求见 [构建与使用](Project/AzureRender/docs/getting-started.md)。

## 验证范围

| 环境 | 已验证范围 |
| --- | --- |
| Windows x64、RTX 4060 Laptop | 1080p 标准负载、完整任务、独立发布与长跑 |
| Windows x64、Intel 核显 | 540p 完整任务、两次重开与退出释放 |
| Ubuntu 24.04 CI | 构建、公共软件渲染回归与文档检查 |

本机交付证据见 [P2 验收](Project/AzureRender/docs/acceptance/p2/2026-10-05.md)。设备与质量配置共同定义兼容范围。

## 仓库结构

```text
Project/AzureRender/src/          引擎、编辑器与 Player
Project/AzureRender/shaders/      Vulkan 着色器
Project/AzureRender/assets_public/ 公共模型、示例和许可
Project/AzureRender/tests/        契约与回归测试
Project/AzureRender/tools/        构建、导入、审计与验收工具
Project/AzureRender/docs/         文档站与阶段证据
Project/AzureRender/portfolio/    精选公共展示及来源清单
.github/workflows/               构建与文档工作流
```

## 开发路线与文档

开发遵循 [引擎开发约束](AGENT.md)。[gkNextEngine 架构借鉴评估](Project/AzureRender/docs/research/2026-10-06-gknextengine.md)列出分级、源码依据与可行性。

[引擎实施计划](Project/AzureRender/docs/plans/2026-10-06-engine-evolution.md)覆盖全部 18 项借鉴。12 个阶段按基础契约、编辑与 AI、专项和交付推进。F4、G8、U3、F5、U4、G9、R7、G10 已验收。

探索与场景检视项目共用可配置系统。F4 至 P3 的功能与交付验收已完成。

编辑器提供共享输入路由、尺度构图和保存保护。
选择服务支持过滤多选、范围选择与大纲揭示。
操纵器提供空间变换、组操作、吸附及取消恢复。
操作见[编辑器交互教程](Project/AzureRender/docs/tutorials/editor-interaction.md)。
步骤见[体验实施计划](Project/AzureRender/docs/plans/2026-10-07-editor-usability.md)。

任务文件、接口、依赖和验收由三个子计划定义。

F1 至 P1 的可玩关卡路线已完成。F3 仓库与文档基础已完成。R6 场景可见性已验收。G7 方向与冲刺已验收。

U2 工作区与教程、P2 展示与独立交付均已验收。

[开发总计划](Project/AzureRender/docs/plans/azure-engine-plan.md)管理阶段状态。[优化实施计划](Project/AzureRender/docs/plans/2026-10-05-quality-round.md)列出任务和验收。[文档站](https://azuredusk026.github.io/AzureRender/)提供主题说明。

## 资产与许可

公开资产、示例和展示媒体使用其随附许可。私有主角及派生素材按本机授权范围保存。第三方许可见 [THIRD_PARTY_NOTICES.md](Project/AzureRender/THIRD_PARTY_NOTICES.md)。

引擎交付与限制见[P3 验收](Project/AzureRender/docs/acceptance/p3/2026-10-07.md)。
