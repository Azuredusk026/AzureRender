# RoomScene 导入与 Player 实机验收记录

## 验收范围

本记录覆盖通用 Unity 导入器在真实 `RoomScene.unity` 上的固定目录回归。所有导出、Player GPU 采样、Python 单测和 CTest 均通过 `D:/Projects/FYP-coordination/tools/dispatch.py` 串行调度。导出目录固定为

`D:/Projects/FYP/Project/AzureRender/build/runs/20261227-225503-a1-uv-hull-project-6ef6bb`

该目录保持 `pinned`。本轮没有创建新的 `a1-uv-*` 目录。临时实验目录已清理，实机截图、动画姿态证据和公开夹具导出清单保留在固定目录的 `tmp` 下。

## 通用导入能力

* `unity_variants.py` 从 Unity 层级发现烘焙时段组，并在每个场景副本中选择唯一时段。导出 `variantSets` 保存默认项、候选根节点和回退天空。
* `unity_variants.py` 发现同一父节点下的互斥装饰兄弟，导出 `decorationSlots`。本场景得到 `eyewear`、`headphone`、`headwear` 和 `cup` 四个槽位，默认项均来自序列化激活态。
* `unity_material.py` 保留标准材质画像和 `unityImportProperties` 扩展。窗口与玻璃语义材质保留几何并进入透明表面画像。
* `unity_ui.py` 自动生成 Canvas 的 `.rml`、`.rcss` 和控件清单。真实场景生成 13 组确定性 UI 文档。
* `unity_scenarios.py` 为各时段复制节点树后再应用选择，避免多个入口共享可变节点。

## 固定包统计

| 项目 | 结果 |
| --- | ---: |
| 场景节点 | 7,391 |
| 网格绑定 | 413 |
| Humanoid 骨骼 | 52 |
| Humanoid 轨道 | 42,909 |
| Player 动画计数 | 562 |
| 动画模型 | 29 |
| 材质画像 | 112，全部带 `profile` |
| 保留 Unity 属性 | 48,075 |
| 外部预制体定义 | 17 |
| 烘焙时段入口 | 4 |
| UI 文档 | 13 |
| UI 控件清单 | 386 |
| 装饰槽位 | 4 |

## 调度与测试

| 任务 | dispatch 号 | 结果 |
| --- | ---: | --- |
| RoomScene 槽位重编译 | 14470 | 成功，15252 条诊断 |
| Unity 导入 Python 单测 | 14469 | 155 项通过 |
| 定向原生 CTest | 14472 | 17 项通过，包含独立动画 GPU |
| 公开 Avatar 夹具双导出与 Player | 14459 | 成功，双导出哈希一致，动画姿态通过 |
| RoomScene 日间 Player | 14471 | 12 帧，零脚本错误，零呈现错误 |
| RoomScene 日落 Player | 14466 | 12 帧，零脚本错误，零呈现错误 |
| RoomScene 夜晚 Player | 14466 | 12 帧，零脚本错误，零呈现错误 |
| RoomScene 阴天 Player | 14467 | 12 帧，零脚本错误，零呈现错误 |
| RoomScene Humanoid 姿态证据 | 14447 | `Animations: 562`，18 个骨骼变化，130 个顶点变化 |

定向 CTest 使用完整 `ctest.exe` 路径并覆盖环境组件、项目启动、glTF 材质与几何、动画图、姿态、重定向、动画回放、独立动画 GPU、动态照度和反射场景。

## 动画与截图证据

姿态证据文件为

`D:/Projects/FYP/Project/AzureRender/build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/roomscene-pose-evidence/evidence.json`

该文件记录 12 帧采样、`maxJointDegrees` 为 4.93476、`movingVertices` 为 130、`changedGt4` 为 24,834。对照截图为 `frame_000000.png` 和 `frame_000006.png`。

四时段首帧路径如下

* [日间 Player 截图](../../../build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/player-evidence/day/capture/frame_000000.png)
* [日落 Player 截图](../../../build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/player-evidence/sunset/capture/frame_000000.png)
* [夜晚 Player 截图](../../../build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/player-evidence/night/capture/frame_000000.png)
* [阴天 Player 截图](../../../build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/player-evidence/cloudy/capture/frame_000000.png)
* [四时段并排对照图](../../../build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/player-evidence/comparison-grid.png)

像素诊断保存在

`D:/Projects/FYP/Project/AzureRender/build/runs/20261227-225503-a1-uv-hull-project-6ef6bb/tmp/player-evidence/visual-regression.json`

四个入口均产生 29 个动画资源、348 个动画帧和 12 张截图。首帧与第 11 帧的变化像素分别为日间 51,292、日落 49,692、夜晚 50,269 和阴天 48,153。

## 当前开放项

本记录保留开放状态。Player 已能稳定加载、注册并运行 562 个动画，画面仍有三类需要原生运行时消费契约才能闭环的差距。

* 外部天空和 NPR 材质需要原生光照、天空和后期管线消费标准画像与 `unityImportProperties`。
* 原版运行时服务选择的猫耳耳机和单杯状态需要通用装饰状态服务应用 `decorationSlots`。
* 13 组 RML 文档需要原生 RmlUi/GameUi 宿主挂载并路由按钮事件。
* 源工程四套 `LightingSettings` 的环境参数相同，时段的曝光和氛围差异需要原生环境管线消费 `lightmapScenarios`。

上述需求已登记在 [`A1-ENGINE-NEEDS.json`](A1-ENGINE-NEEDS.json)。
