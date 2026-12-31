# AzureRender 文档

> 文档类型：文档总入口
> 状态：生效
> 更新日期：2026-12-31
> 适用范围：Windows 编辑器、独立 Player、源码与发行工具

[项目现状](project-status.md)列出已验证范围和使用限制。
首次构建从[环境与依赖](getting-started.md)开始。
使用独立源码包时，按包内 `BUILD-CLEAN.md` 配置。

## 构建与发行

| 任务 | 入口 |
| --- | --- |
| 导出独立引擎源码 | [纯净源码命令](../README.md#导出纯净源码)、[发行审计](acceptance/release/2026-12-31-engine-audit.md) |
| 运行 Studio 与核对版本 | [启动入口](../README.md#启动-studio)、[源码和整机验收](acceptance/release/2026-12-31-clean-source-release.md) |
| 单独研究渲染器 | [构建范围](development/build-scopes.md)、[无设备帧图](../examples/render-graph/README.md)、[可视化查看器](../examples/render-graph/inspect.html) |
| 从源码定位实现 | [源码导航](development/source-navigation.md)、[构建目标](architecture/build-targets.md)、[开发命令](reference/developer-cli.md) |
| 创建并发布项目 | [项目中心](tutorials/project-center.md)、[首个游戏](tutorials/editor-first-game.md)、[构建与试玩](runtime/game-publishing.md) |

## 使用编辑器

窗口随工程插件与偏好开放。`Ctrl+K` 可搜索中英文命令。
[操作指南](tutorials/editor-interface.md)介绍布局和输入，详见[交互回放](../tests/python/editor-experience.md)。

| 制作任务 | 入口 |
| --- | --- |
| 体验插件协作 | [夜航信标](../examples/studio-starter/README.md)、[玩家指南](../examples/studio-starter/GAME-GUIDE.md)、[编辑与读档验收](acceptance/studio-starter/README.md) |
| 制作粒子效果 | [粒子池、寿命曲线与视口预览](../src/plugins/vfx_editor/README.md) |
| 编辑材质与镜头 | [材质节点、局部体积与相机栈](../src/plugins/material_graph/README.md) |
| 选择与扩展工具 | [插件工厂和项目生命周期](architecture/editor-plugins.md)、[编辑操作](runtime/edit-operations.md) |
| 编排叙事与玩法 | [最小工程](../examples/narrative/README.md)、[指令](architecture/narrative-commands.md)、[播放](architecture/narrative-playback.md)、[同场景交互](architecture/narrative-gameplay.md) |
| 制作视觉小说 | [车站短篇](../examples/visual-novel/README.md)、[多章节示例](../examples/after-rain/README.md)、[时间轴与热重载](runtime/visual-novel.md)、[演出验收](acceptance/visual-novel/README.md) |
| 编辑游戏界面 | [界面设计器](../src/plugins/ui_editor/README.md)、[RmlUi 运行时](runtime/editor-game-ui.md)、[双端回放](acceptance/ui-editor/2026-12-31-ui-editor.md) |
| 导入 Unity 资产 | [编译器与向导](../tools/importers/unity/README.md)、[公共 Lua 脚本](../assets_public/importers/unity/runtime/README.md)、[动画绑定](architecture/unity-animation-binding.md) |
| 编辑多层动画和音频 | [动画状态机](../src/plugins/animator_graph/README.md)、[混音与试听](../src/plugins/audio_mixer/README.md)、[插件实测](../tests/plugins/README.md) |
| 装配运行服务 | [系统组合](runtime/system-composition.md)、[运行时服务](architecture/runtime-services.md)、[Lua 与脚本](runtime/scripts-gameplay.md)、[托管脚本](tutorials/managed-scripts.md) |

## 编写渲染功能

| 任务 | 入口 |
| --- | --- |
| 跟踪一帧 | [场景到提交](architecture/frame-walkthrough.md)、[渲染图](runtime/render-graph.md)、[工作台](architecture/render-workbench.md) |
| 注册 URP 风格的功能 | [事件与执行顺序](architecture/render-pipeline.md#视图生命周期)、[帧数据](architecture/render-view-resources.md)、[管线契约验收](acceptance/render-core/2026-12-29-engine-contracts.md) |
| 配置多视图和后期 | [相机栈](architecture/camera-stack.md)、[视图寿命](runtime/view-renderer.md)、[Volume 混合](architecture/volume-components.md)、[逐帧验收](acceptance/a2-view-execution-2026-12-31.md) |
| 诊断启动与迭代耗时 | [PSO 缓存](runtime/pipeline-cache-checkpoints.md)、[预热、渲染与脚本热重载](../tests/PerformanceAndReload.md) |
| 设置光照与材质 | [工作室环境](runtime/environment-assets.md)、[时段](runtime/lighting-scenarios.md)、[风格化材质](runtime/stylized-toon-material.md) |
| 制作场景效果 | [短绒](runtime/mesh-strands.md)、[颗粒地表](runtime/granular-surface.md)、[海洋](acceptance/ocean/2026-12-26-lagoon.md)、[分层二维画面](architecture/layered-2d.md) |

## 协作与历史

- [开发总计划](plans/azure-engine-plan.md)、[协作与验收](development-workflow.md)、[产物管理](development/artifact-retention.md)。
- [文档规范](documentation-standard.md)、[目录与命名](development/project-layout.md)、[工具索引](../tools/README.md)。
- [阶段状态表](plans/current-stage-status.md)、[规划快照](history/2026-12-26-planning/index.md)、[历史索引](history/2026-12-20-engine-index.md)。
- [冻结项目工具](../archive/README.md)与[论文实验入口](../experiments/thesis/README.md)分别保存专项资料。
