# AzureRender 文档

> 文档类型：文档总入口
> 状态：生效
> 更新日期：2026-12-31
> 适用范围：AzureRender 引擎、编辑器、工具与历史资料导航

AzureRender 提供 Windows 编辑器、原生 Vulkan 渲染核心与独立 Player。
本页只保留高信噪比的核心入口，按用途分为五组。

## 1. 必读真源

| 目标 | 入口 |
| --- | --- |
| 了解当前方向与优先级 | [开发总计划](plans/azure-engine-plan.md) |
| 了解已验证能力与限制 | [项目现状](project-status.md) |
| 了解任务预算与验收流程 | [协作与验收](development-workflow.md) |
| 了解文档分层与防膨胀规则 | [文档规范](documentation-standard.md) |
| 了解产物清理与空间约束 | [产物管理](development/artifact-retention.md) |

## 2. 渲染核心与工作台

| 目标 | 入口 |
| --- | --- |
| 沿首帧追踪资源依赖与提交 | [一帧的执行路径](architecture/frame-walkthrough.md) |
| 使用实时渲染图与通道对比 | [渲染管线工作台](architecture/render-workbench.md)、[工作台启动](runtime/workbench-launch.md) |
| 配置相机输出与屏幕效果 | [视图渲染与资源寿命](runtime/view-renderer.md) |
| 选择工作室光照和相机背景 | [环境面板](runtime/environment-assets.md)、[工作室图库](../assets_public/studiolights/README.md)、[角色毛发验收](acceptance/strands/2026-12-31-indoor-world.md) |
| 编写渲染功能 | [通道事件](architecture/render-pipeline.md#视图生命周期)、[视图与帧数据](architecture/render-view-resources.md)、[体积组件](architecture/volume-components.md) |
| 为沙丘和雪原添加可变形地表 | [颗粒地表](runtime/granular-surface.md)、[风痕沙海](../projects/dune-sea/README.md)、[足迹与回填验收](acceptance/granular/2026-12-30-dune-footprints.md)、[滑行与风沙验收](acceptance/granular/2026-12-30-dune-wind.md) |
| 查看星轨仪源码审阅证据 | [渲染核心源码审阅](acceptance/render-core/2026-12-20-source-review.md) |
| 了解渲染器、管线与构建边界 | [渲染器架构](architecture.md)、[管线与功能](architecture/render-pipeline.md)、[构建目标](architecture/build-targets.md) |
| 导出独立可审阅的渲染源码 | [构建范围](development/build-scopes.md#导出渲染源码) |
| 核对渲染分层与架构借鉴 | [渲染核心分层计划](plans/2026-12-20-render-core.md)、[Filament 借鉴评估](research/2026-12-20-filament.md) |

## 3. 运行时、2D 与内容制作

| 目标 | 入口 |
| --- | --- |
| 构建、启动与 CLI 参考 | [构建与使用](getting-started.md)、[开发命令参考](reference/developer-cli.md) |
| 配置离屏相机与叠加层 | [相机来源与渲染顺序](architecture/camera-stack.md)、[投影偏移](runtime/camera-projection-offset.md)、[参考相机](runtime/scene-reference-camera.md) |
| 制作并发布首个项目 | [首个游戏教程](tutorials/editor-first-game.md)、[项目中心](tutorials/project-center.md)、[Windows 发布](runtime/game-publishing.md) |
| 导入 Unity 工程并核对运行结果 | [场景导入](architecture/unity-import.md)、[动画绑定](architecture/unity-animation-binding.md)、[独立 Player 验收](acceptance/unity-a1/2026-12-27.md) |
| 配置风格化赛璐璐材质 | [阴影、逆光、MatCap 和贴图输入](runtime/stylized-toon-material.md)、[自发光颜色动画](runtime/stylized-toon-material.md#自发光颜色动画) |
| 配置窗外云层、星空与室内灯光 | [关卡光照与窗外天空](runtime/lighting-scenarios.md)、[四时段与角色材质](acceptance/a2-room-lighting-2026-12-29.md)、[天气与剧情特效](acceptance/a2-window-contracts-2026-12-29.md) |
| 核验角色动作和界面合成 | [五层动画与多槽位装饰](acceptance/a2-room-motion-2026-12-29.md)、[界面与室内遮光](acceptance/a2-roomscene-lighting-2026-12-28.md) |
| 接入二维内容与演出基础 | [二维内容](runtime/scene-2d.md)、[脚本与玩法](runtime/scripts-gameplay.md)、[游戏界面](runtime/editor-game-ui.md) |
| 扩展项目编辑器 | [插件契约](architecture/editor-plugins.md)、[最小叙事工程](../examples/narrative/README.md)、[启停验收](acceptance/visual-novel/2026-12-29-plugins.md) |
| 定义叙事指令 | [参数、端口、校验和执行方式](architecture/narrative-commands.md) |
| 运行叙事图 | [游标、黑板、断点和舞台投影](architecture/narrative-playback.md) |
| 接入同场景玩法 | [指令与回执](architecture/narrative-gameplay.md)、[消息投递](architecture/gameplay-signals.md) |
| 接入叙事场景 | [运行系统](architecture/narrative-runtime.md)、[舞台与皮肤](architecture/narrative-stages.md)、[脚本服务](architecture/scene-services.md) |
| 制作视觉小说与调查场景 | [从模板新建](tutorials/project-center.md#新建视觉小说)、[分层画面](architecture/layered-2d.md)、[多轨时间轴](runtime/visual-novel.md#story-timeline)、[视口热区](runtime/visual-novel.md#视口热区)、[剧本热重载](runtime/visual-novel.md#外部修改与试玩)、[脚本变量观察](runtime/scripts-gameplay.md#脚本变量观察)、[车站示例](../examples/visual-novel/README.md) |
| 制作多章节互动短篇 | [雨线以南](../examples/after-rain/README.md)、[章节文件](runtime/story-chapters.md)、[剧本检查](runtime/story-checks.md)、[视口排版](runtime/story-layout.md)、[玩家界面](runtime/visual-novel-player.md)、[字幕与视频](runtime/game-ui-media.md)、[实机验收](acceptance/visual-novel/README.md) |
| 发布独立游戏 | [构建与试玩](runtime/game-publishing.md#构建游戏)、[发行事务](runtime/game-publishing.md#发行事务)与[发布操作](runtime/edit-operations.md) |
| 理解装配、编辑与预览 | [系统装配](runtime/system-composition.md)、[编辑操作](runtime/edit-operations.md)、[草稿预设](runtime/workbench-presets.md) |
| 接入可选运行服务 | [会话服务](architecture/runtime-services.md)、[场景服务](architecture/scene-services.md) |
| 理解动画预览与资产交换 | [逐帧预览](runtime/animation-workbench.md)、[资产与编辑器](assets-and-editor.md)、[资产交换](runtime/asset-exchange.md) |

![编辑器中选中的 Manny 和蓝色向导](media/editor-workspace.webp)

## 4. 专题与交付参考

| 研究 | 入口 |
| --- | --- |
| 类边境检察官剧情游戏 | [市场调研与 AzureRender 设计草案](research/2026-12-26-border-inspector-games.md) |

| 专题 | 入口 |
| --- | --- |
| 海天与浅水观测站 | [观测站计划](plans/2026-12-24-ocean-observatory.md)、[浅海复拍](acceptance/ocean/2026-12-26-lagoon.md) |
| 网格毛发 | [实施与检查](plans/2026-12-30-mesh-strands.md)、[Blender 网格制作](../projects/ember-grove/authoring/README.md) |
| 毛发渲染 | [短绒组件、引导丝和透明合成](runtime/mesh-strands.md) |
| 视口指针 | [指针采样、控件归属与节点服务](runtime/viewport-pointer.md) |
| 暮林小熊猫 | [试玩工程](../projects/ember-grove/README.md)、[操作说明](../projects/ember-grove/GAME-GUIDE.md)与[画面及性能](acceptance/strands/2026-12-30-ember-grove.md) |
| 中庭交互与风格化角色 | [中庭计划](plans/2026-12-20-atrium-rendering.md)、[中庭验收](acceptance/nr/atrium-motion-and-lighting.md) |
| 论文三路径基准 | [论文实验入口](../experiments/thesis/README.md)、[实验状态](../experiments/thesis/docs/status.md) |
| 源码检索与目录规范 | [源码导航](development/source-navigation.md)、[目录与命名](development/project-layout.md) |
| 查找冻结的项目工具 | [归档索引与复验](../archive/README.md) |

## 5. 历史计划与阶段记录

- [统一阶段状态表](plans/current-stage-status.md)记录早期阶段代号与门禁状态。
- [2026-12-26 规划归档](history/2026-12-26-planning/index.md)保存重构前的总计划与现状快照。
- [2026-12-20 索引快照](history/2026-12-20-engine-index.md)保存原工程首页的专题与验收链接。
- [2026-10-12 规划快照](history/2026-10-12-planning/index.md)保存更早期总计划与路线快照。

