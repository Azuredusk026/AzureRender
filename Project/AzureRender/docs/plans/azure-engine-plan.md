# 开发总计划

> 文档类型：总计划
> 状态：生效
> 更新日期：2026-12-31
> 适用范围：AzureRender 引擎主干研发优先级与阶段状态

## 最终目标与开发原则

交付可配置、可扩展、可组合的通用实时渲染与创作引擎。
编辑器与独立 Player 共用运行时、资产、渲染图与脚本契约。
当前研发重点转向灵活可编程渲染管线、工作台与 2D 高表现力渲染。
同时建设通用 Unity 自动化导入编译器与引擎原生视觉能力。

物理与非目标 3D 动画转为按需维护，保持既有回归稳定。
严禁以堆砌项目专用胶水脚本代替引擎通用能力建设。
验收聚焦高价值实机效果与精简契约结论，不向本页追加微步流水账。
完整规则见仓库[开发规则](../../../../AGENT.md)。

## 当前工作线状态

| 工作线 | 当前状态 | 方向与主要依据 |
| --- | --- | --- |
| 渲染管线工作台（WB） | 活跃收口 | [工作台架构](../architecture/render-workbench.md)、[验收记录](../acceptance/workbench/render-workbench.md) |
| 海天与浅水观测站（Ocean） | 阶段 N 收口 | [观测站计划](2026-12-24-ocean-observatory.md)、[浅海复拍](../acceptance/ocean/2026-12-26-lagoon.md) |
| 网格毛发与暮林小熊猫 | 刚性短绒与交互试玩 | [毛发计划](2026-12-30-mesh-strands.md)、[实机验收](../acceptance/strands/2026-12-30-ember-grove.md) |
| 工作室环境与角色采光 | 完成原生图库、异步换图与两种造型的本机验收 | [环境资源](../runtime/environment-assets.md)、[验收记录](../acceptance/strands/2026-12-31-indoor-world.md) |
| 风痕沙海 | D5 完成足底逐步承重与自然回填的本机验收 | [执行计划](2026-12-29-granular-surface.md)、[颗粒地表](../runtime/granular-surface.md)、[足迹验收](../acceptance/granular/2026-12-30-dune-footprints.md)、[滑沙验收](../acceptance/granular/2026-12-30-dune-wind.md) |
| 通用 Unity 导入与原生 NPR 能力 | 主线 A 集成验收 | 自动化导入器、URP 风格 NPR、后期、烘焙氛围与 5 层状态机 |
| 2D 高表现力渲染与轻玩法运行时 | 主线 B 集成验收 | 基于[二维内容](../runtime/scene-2d.md)与工作台打造演出运行时 |
| 01 中庭交互与光照 | 已封板交付 | [中庭计划](2026-12-20-atrium-rendering.md)、[正式包验收](../acceptance/nr/atrium-motion-and-lighting.md) |
| 渲染核心分层（RC） | 基线已归档 | [分层计划](2026-12-20-render-core.md)、[源码审阅](../acceptance/render-core/2026-12-20-source-review.md) |
| 引擎中层解耦 | 四项实现已接入 | [渲染事件、相机栈、运行时服务和工具分区](2026-12-29-engine-contracts.md)、[验收与限制](../acceptance/render-core/2026-12-29-engine-contracts.md) |
| 02 聪音房间旧手写胶水线 | 已止损冻结 | 保留既有交付，后续改由主线 A 驱动。[原移植计划](2026-11-16-npr-room-reproduction.md) |
| 04 第三人称物理游乐场 | 冻结维护 | 保留既有回归与展示。[接入指南](../runtime/reusable-3c-physics-module.md) |
| 论文三路径基准（Thesis） | 待人工交件 | V4 复测与核验完成，待签字与查重。[实验状态](../../experiments/thesis/docs/status.md) |

## 近期执行顺序

### P0 现场收口与磁盘治理

1. 完成渲染管线工作台与浅水观测站在途队列收尾并封板。
2. 及时回收中间运行目录，稳守共享卷安全水位。
3. 房间专用脚本冻结于 `archive/npr_room/`，复验沿用[归档入口](../../archive/README.md)。

### P1 主线 A：Unity 自动导入编译器与原生能力

1. [通用导入编译器](../architecture/unity-import.md)解析 Unity 场景、外部预制体、材质与烘焙时段。[人形动画](../architecture/unity-animation-binding.md)按目标骨架重定向并绑定运行角色。公开夹具与原工程已通过[独立 Player 验收](../acceptance/unity-a1/2026-12-27.md)。
2. **原生 NPR 与后期氛围**：接入 Bloom、色调映射、LUT、Volume 混合、Lightmap 与 SH 探针。
3. **5 层实时动画状态机**：在现有动画图上补齐多层融合、遮罩与参数驱动转场。
4. 以最小公开夹具与聪音核心房间双场景验证通用导入与画质跃升。

### P2 主线 B：2D 高表现力渲染与视觉小说运行时

1. **2D 分层与实时打光**：支持背景、立绘与前景视差，接入法线与遮罩实时受光。
2. **共享后期与工作台编排**：复用 RenderGraph 后期与草稿预设，支持节点实时调试。
3. 以[车站短篇](../../examples/visual-novel/README.md)验证曲线轨道、差分、场景调查与活动交接。
4. 以[雨线以南](../../examples/after-rain/README.md)验证分章写作、图诊断、视口排版、媒体演出和阅读进度。
5. 对同一工程复核已安装编辑器与独立游戏的画面、声音、存读和输入，见[验收索引](../acceptance/visual-novel/README.md)。

## 候选功能与平台边界

完整二维可视编辑器、通用着色程序图与完整 USD 交换仍属候选。
进入实施前须明确使用场景、支持边界与验收范围。
Android 平台保持延期（`Deferred`），桌面制作与发布是当前平台范围。

## 状态维护与历史归档

- 现行能力与限制见[项目现状](../project-status.md)。
- 历史阶段机器状态见[统一状态表](current-stage-status.md)。
- 验收与协作流程见[协作与验收](../development-workflow.md)。
- 重构前完整总计划快照见[2026-12-26 规划归档](../history/2026-12-26-planning/azure-engine-plan.md)。
- 更早期规划快照见[2026-10-12 规划归档](../history/2026-10-12-planning/azure-engine-plan.md)。
