# 项目现状

> 文档类型：状态概览
> 状态：生效
> 更新日期：2026-12-31
> 适用范围：AzureRender 当前已验证能力、活跃限制与待补项

## 已验证的核心能力

引擎以实时渲染与灵活可编程管线为核心。
Windows 编辑器与独立 Player 共用 Vulkan 渲染器、运行时和资产契约。
Player 构建目标严格独立于编辑器与 ImGui 依赖。

| 能力域 | 已验证范围 | 权威入口 |
| --- | --- | --- |
| 渲染核心与图编译 | 帧图依赖调度、通道分组、分簇光照与同像素路径切换 | [一帧执行路径](architecture/frame-walkthrough.md)、[源码审阅](acceptance/render-core/2026-12-20-source-review.md) |
| 渲染管线工作台 | 实时节点画布、逐通道计时对比、草稿预设、姿态预览与独立包 | [工作台架构](architecture/render-workbench.md)、[工作台验收](acceptance/workbench/render-workbench.md) |
| 工作室环境与网格毛发 | Windows Vulkan 支持分类选图、材质球预览和短毛采光，照明与背景可独立调节。角色样件可切换两套造型 | [环境面板](runtime/environment-assets.md)、[网格毛发](runtime/mesh-strands.md)、[实机验收](acceptance/strands/2026-12-31-indoor-world.md) |
| 视觉小说与分层演出 | Windows 车站示例的双画面转场、网格柔动、分层粒子、五轨编辑、场景调查、[外部修改预览](runtime/visual-novel.md#外部修改与试玩)与[变量观察](runtime/visual-novel.md#试玩时观察变量) | [屏幕转场](acceptance/visual-novel/2026-12-28-screen-transitions.md)、[网格与粒子](acceptance/visual-novel/2026-12-28-mesh-particles.md)、[时间轴](acceptance/visual-novel/2026-12-28-timeline.md)、[独立发行](acceptance/visual-novel/2026-12-28-exploration.md)、[热重载](acceptance/visual-novel/2026-12-29-reload.md) |
| Windows 游戏发行 | 挂载副本校验、独立启动自检、目录与 ZIP 复核、编辑器内发起试玩 | [发布指南](runtime/game-publishing.md)、[发行事务](acceptance/visual-novel/2026-12-28-publish-pipeline.md)、[发布面板](acceptance/visual-novel/2026-12-28-editor-publish.md) |
| 分章写作和阅读 | Windows Release 支持多文件剧本、图诊断、五区布局、双语字幕、配音口型与视频。玩家可存读、回退、重听和回看场景 | [雨线以南](../examples/after-rain/README.md)、[操作说明](../examples/after-rain/GAME-GUIDE.md)、[验收索引](acceptance/visual-novel/README.md) |
| 项目模板 | 启动窗口和编辑器共用模板目录。视觉小说项目支持改写、撤销、重做与发布 | [新建工程](tutorials/project-center.md#新建视觉小说)、[模板验收](acceptance/visual-novel/2026-12-28-template.md) |
| 环境与海洋水体 | 物理大气、三维云、浅水传播、礁石阻流、双向穿水与焦散 | [观测站验收](acceptance/ocean/2026-12-24-observatory.md)、[浅海复拍](acceptance/ocean/2026-12-26-lagoon.md) |
| 刚性网格短绒 | 静态三角网格布根、GPU 引导丝、交互、双峰高光与加权透明。支持节点整体运动，蒙皮和长发碰撞尚未接入 | [毛发组件](runtime/mesh-strands.md)、[暮林小熊猫验收](acceptance/strands/2026-12-30-ember-grove.md) |
| 颗粒地表 | 脚跟和前掌逐步承重，离地后自然回填。支持横坡滑沙、双足滑痕、沙浪和贴地风沙。20 米窗口保存形变，碰撞使用基础网格 | [风痕沙海](../projects/dune-sea/README.md)、[地表装配](runtime/granular-surface.md)、[足迹验收](acceptance/granular/2026-12-30-dune-footprints.md)、[滑沙验收](acceptance/granular/2026-12-30-dune-wind.md) |
| 场景与风格化角色 | 帝江号中庭正式包主机位 SSIM 0.951079，三区亮度达标 | [中庭验收](acceptance/nr/atrium-motion-and-lighting.md)、[画质分级](runtime/render-quality.md) |
| 渲染与运行时契约 | 通道按事件声明，图按资源读写排序。相机栈解析目标、主视图和叠加顺序。会话按需挂载服务 | [相机栈](architecture/camera-stack.md)、[服务](architecture/runtime-services.md)、[验收范围](acceptance/render-core/2026-12-29-engine-contracts.md) |
| 视图与网格执行 | 主视图与纹理视图共用录制入口。网格按配置组合特性，主相机按层筛选体积，计时按帧号关联 | [视图渲染](runtime/view-renderer.md)、[逐帧验收](acceptance/a2-view-execution-2026-12-31.md) |
| 运行时与界面脚本 | ECS、反射、Lua 数据表、RmlUi 界面回放、会话日历与存档 | [系统装配](runtime/system-composition.md)、[脚本与玩法](runtime/scripts-gameplay.md)、[游戏界面](runtime/editor-game-ui.md) |
| 物理与角色示例 | Manny 游乐场、装卸区与动画图回归，目前转为冻结维护 | [第三人称模块](runtime/reusable-3c-physics-module.md)、[角色管线](engineering-notes/character-pipeline.md) |
| 论文独立基准 | 三条渲染路径双设备复测与 V4 核验完成 | [实验状态](../experiments/thesis/docs/status.md)、[复测核对](../experiments/thesis/delivery/2026-12-25-remeasurement/README.md) |

## 当前限制与架构待补项

- [Unity 导入器](architecture/unity-import.md)可编译外部预制体、离散烘焙时段与人形动画。[独立 Player 验收](acceptance/unity-a1/2026-12-27.md)覆盖四个时段与角色逐帧蒙皮。自定义脚本与材质兼容范围见导入诊断。
- 原生 NPR、Volume 后期混合、Lightmap 与 SH 探针按模块进行实机验收。
- [常驻光照切换](runtime/lighting-scenarios.md)支持程序化云层、星空、局部灯具与分时段调色。
  [RoomScene 实拍](acceptance/a2-room-lighting-2026-12-29.md)覆盖四时段切换、发丝光带、皮肤与衣料软影及五层动画。
  [原生能力清单](acceptance/unity-a1/A1-ENGINE-NEEDS.json)逐项给出窗景、剧情、装饰与界面的验证范围。
- [多层动画图](architecture/animation-layers.md)已验证五层融合、遮罩、转场和模型重绑。多网格联动仍需单独验收。
- [二维内容](runtime/scene-2d.md)的分层视差、实时打光与共享后期正在进行双端验收。
- **部分实机帧预算待复核**：观测站水下机位与中庭部分轮次受热降频影响，需在稳定温度余量下复测。
- **论文交件待人工完成**：本人签字、导师确认、日志核实与正式查重报告仍待校方流程。

## 历史记录查询

本页仅反映现行能力与边界，不再累加历史单次调试流水账。
重构前的完整现状与逐项记录见[2026-12-26 现状快照](history/2026-12-26-planning/project-status.md)。
早期专题索引见[2026-12-20 索引快照](history/2026-12-20-engine-index.md)。
历史阶段代号状态见[统一状态表](plans/current-stage-status.md)。
