# A2 RoomScene 时段光照与原生环境回退验收

> 文档类型：阶段验收记录
> 更新日期：2026-12-28
> 适用范围：A1 固定包、独立 AzurePlayer、Release CTest

## 范围

本轮消费固定包 `20261227-225503-a1-uv-hull-project-6ef6bb`。包内包含 7,391 个节点、13 组 `uiDocuments`、4 个 `decorationSlots` 和四个 `lightmapScenarios` 入口。

## 已实现的通用能力

- `Level::load` 按 `lightmapScenarios[].variants[].level` 识别当前入口，应用日间、日落、夜晚和阴天的程序化天空颜色、强度与曝光，并把时段写入资源重载键。
- `CharacterSceneRenderer` 在环境纹理缺失、投影类型不兼容或 HDR RGB 全零时生成程序化 HDR 天空。缺失或全零的偏心反射探针复用同一环境纹理。
- `mesh.frag` 对空烘焙图集使用当前天空和法线方向的低频回退，避免室内表面落入死黑或紫灰。
- Unity Canvas 导出器固定根节点视口尺寸，将额外 CSS 声明写入规则内部，并为文本和按钮提供可用的 `LatoLatin` 字体族。导出契约测试覆盖 RML、RCSS、控制清单和规则闭合性。

## 四时段实机证据

以下截图均由独立 AzurePlayer 以 960×540、固定步长、单帧采集。为避免当前 authored HUD 的调试面板遮挡画面，四张画质证据关闭了显式 `azure.game-ui` 挂载。时段光照、天空、烘焙回退、角色材质与装饰网格仍在同一固定包中运行。

四时段拼图位于 D:\Projects\FYP\Project\AzureRender\build\runs\20261227-225503-a1-uv-hull-project-6ef6bb\tmp\lighting-fallback-20261228\comparison-grid-final-clean.png。

| 时段 | 截图 |
| --- | --- |
| day | D:\Projects\FYP\Project\AzureRender\build\runs\20261227-225503-a1-uv-hull-project-6ef6bb\tmp\lighting-fallback-20261228\day\capture\frame_000000.png |
| sunset | D:\Projects\FYP\Project\AzureRender\build\runs\20261227-225503-a1-uv-hull-project-6ef6bb\tmp\lighting-fallback-20261228\sunset\capture\frame_000000.png |
| night | D:\Projects\FYP\Project\AzureRender\build\runs\20261227-225503-a1-uv-hull-project-6ef6bb\tmp\lighting-fallback-20261228\night\capture\frame_000000.png |
| cloudy | D:\Projects\FYP\Project\AzureRender\build\runs\20261227-225503-a1-uv-hull-project-6ef6bb\tmp\lighting-fallback-20261228\cloudy\capture\frame_000000.png |

实拍结果已出现明确的蓝天日间、橙红日落、深蓝夜间暖灯和柔白阴天差异。原版参照图位于 `D:\Unity\Unity Project\Recovery\Evidence\OriginalGameCapture\`，对应文件为 `original-day-room-1280.png`、`original-sunset-room-1280.png`、`original-night-room-1280.png` 和 `original-cloudy-room-1280.png`。

## HUD 与装饰槽位状态

固定包保留 13 组 RML 文档和 4 个装饰槽位元数据。调度 `14635` 以完整 HUD 挂载运行独立 Player，`uiDrawCalls` 为 174，脚本与呈现错误为空，字体缺失警告为 0。随后用通用 `uiHiddenNameContains` 回退过滤源工程未激活的模态面板，调度 `14691` 实机复核前景合成无遮挡。该帧验证的是安全回退路径，未把源工程全部交互面板标记为视觉等价。

## 调度与回归

| 项目 | 调度任务 |
| --- | ---: |
| Release `AssetLevel` 与 `LayeredRigPresentation` | `14605` |
| Release `NativeLightingPipelineGpu` | `14610` 中首项通过 |
| Release `ImportedMaterialStencilGpu` | `14613` |
| Unity UI 导出契约 | `14634` |
| HUD 安全回退实机复核 | `14691` |
| day / sunset / night / cloudy 画质截图 | `14579` / `14582` / `14586` / `14588` |

所有构建、CTest 和 GPU 任务均经 `D:/Projects/FYP-coordination/tools/dispatch.py` 提交。没有重启历史 Debug/Release GPU 矩阵。

## 未闭合项

四时段渲染链已完成实机画质闭环。A1 authored HUD 仍需要补齐源工程字体、调试层可见性和全屏布局缩放，之后才能把 `azure.game-ui` 重新打开并作为最终前景合成证据。当前记录因此是阶段验收，不是最终封存记录。
