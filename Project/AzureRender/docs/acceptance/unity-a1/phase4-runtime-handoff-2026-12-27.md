# 阶段四 聪音完整运行时联调交接

> 本页保留阶段四的数据和点击证据。该阶段的日间首帧存在大面积深色遮挡，未通过视觉复核。
> 原始画面和日志已归档至固定包 `tmp/runtime-contract-evidence/day4/hud-before.zip`。
> 当前操作、实拍和验收范围见[阶段五主界面与时段切换](phase5-hud-2026-12-28.md)。

本记录汇总通用导入器已经交付给运行时宿主的完整数据面，并列出仍需原生引擎消费的接口。
固定包目录保持 `pinned`，本轮没有创建新的 `a1-uv-*` 目录。

## 已交付数据面

固定包同时包含以下入口和数据。

* 五个 Build Settings 场景入口 `Boot`、`AssetLoad`、`Entry`、`RoomScene`、`Transition`
* 四条连续 `next` 转场边，启动场景为 `Boot`
* `project-data.azluadata`，包含 1,554 个音频条目和 20 个 `MasterData` ScriptableObject 条目
* 四套烘焙时段、探针采样、材质画像、外部预制体定义和 4 个装饰槽位
* 五层动画控制器与 562 个可加载动画片段
* 13 组 Canvas 的 RML、RCSS 和控件标识清单

固定消费包已将 `roomscene_chiyin_materials.json` 复制到
`project/assets/material-profiles/roomscene_chiyin_materials.json`。
`unity-import.json` 与 `runtime-adapters.azluadata` 均记录
`ruleCount=8` 和同一 SHA-256，运行时读取画像不依赖源工程路径。

## 独立 Player 证据

| 校验 | dispatch 号 | 结果 |
| --- | ---: | --- |
| 五场景编译 | 14452 | 五个场景均生成项目入口 |
| 五场景 Player smoke | 14454 | 每个入口 3 帧，返回码 0，无脚本或呈现错误 |
| RoomScene 四时段 Player | 14466–14467 | 每个入口 12 帧，`Animations: 562`，返回码 0 |
| RoomScene 姿态证据 | 14447 | 18 个关节变化，130 个蒙皮采样点移动，12 帧 |
| 定向原生 CTest | 14472 | 17 项通过，包含独立动画 GPU 检查 |

## 待原生宿主消费的接口

实机截图仍显示天空、时段亮度、默认装饰状态和 HUD 与 `OriginalGameCapture` 有差异。
这些差异已经写入 `A1-ENGINE-NEEDS.json`，当前条目包括材质/NPR 合同、时段光照与天空、装饰状态服务、RmlUi 挂载和音频解析。四时段复拍的 RCSS 解析诊断已清零，Player 日志均为 0 个 `Syntax error`。
导入器保持通用数据契约，后续以同一固定包复拍并比较四时段截图，不在 `tools/npr_room/` 增加场景专用脚本。

本记录不宣告完整画质和交互收尾，直到原生宿主消费上述契约并通过实机对照。

## 固定包运行时适配复核

本轮继续复用 `20261227-225503-a1-uv-hull-project-6ef6bb`，没有新建导出目录。
运行时清单 SHA-256 为 `3eb039b19516a585eaa6ded7bdb8e4d29fcdcad1e0e5ad1f94b43643a9734386`。
固定包现含 42 张 UI Sprite 裁剪图、13 组带 RCSS 链接的 RML、一个主 HUD 挂载、
4 个装饰槽位默认选择、95 条装饰绑定和四套独立 lightingScenario 参数。

| 项目 | dispatch 号 | 结果 |
| --- | ---: | --- |
| 固定包运行时适配封包 | 14570 | 成功，输出哈希全部一致 |
| Python 导入器回归 | 14564 | 全部通过 |
| RoomScene Player 日间复核 | 14574 | 12 帧，29 个动画，348 个动画帧，UI draw calls 2088，零脚本/呈现错误 |
| RoomScene Player 日落、夜晚、阴天 | 14555、14560 | 每个入口 12 帧，29 个动画，348 个动画帧，首尾帧均发生像素变化，零致命错误 |

截图位于固定包的 `tmp/player-evidence-refresh/{day,sunset,night,cloudy}/capture/frame_000000.png`。
视觉诊断位于 `tmp/player-evidence-refresh/visual-regression-refresh.json`，当前四套时段
仍与 `OriginalGameCapture` 存在亮度、天空和 NPR 材质差异，相关原生消费需求保留在
`A1-ENGINE-NEEDS.json`。装饰槽位已进入通用数据契约，SkinnedMeshRenderer 子网格切换、
音频播放和按钮事件桥接仍需原生宿主继续消费。

## 单杯与共享 glTF 复核

本轮把重复装饰实例规则提升为通用契约。`hideAncestorNameContains` 可按层级祖先过滤
共享 glTF 子网格和静态批次实例，`AZURE_node_opacity` 写入时同步声明
`extensionsUsed`，共享角色资源保持可见，子网格由 glTF 节点控制。

| 校验 | dispatch 号 | 结果 |
| --- | ---: | --- |
| Python 导入器回归 | 14734、14731、14726、14723、14703 | 最终 159 项通过 |
| 固定包增量适配 | 14735、14732、14727、14724、14719、14717 | 成功，未创建新目录 |
| 日间 Player 单杯复核 | 14736 | `Animations: 562`，29 个动画资源，348 帧，12 张截图，49,351 个首尾帧变化像素 |
| 日落、夜晚、阴天 Player | 14737、14738、14739 | 每个 562/29/348/12，首尾帧变化像素分别 46,998、46,661、45,778 |
| 定向原生 CTest | 14680 | `GameUiRenderer`、`GameUi`、`AnimationGraph`、`AnimationReplayChecks` 四项通过 |

四时段最新截图位于固定包 `tmp/player-evidence-cssfix/{day,sunset,night,cloudy}/capture/frame_000000.png`。
四个 `runtime.json` 均为零 `scriptErrors`、零 `presentationErrors`，当前 UI draw calls 为 96，
`audioStarts` 为 0。画面已消除默认贝雷帽、猫耳头饰和咖啡机重复杯子，仍保留天空、NPR、
曝光、字体和原生 HUD 事件桥接差异，不能视为完整画质和交互收尾。
最新像素诊断保存在 `tmp/player-evidence-cssfix/visual-regression-final.json`，四时段
Player 与 `OriginalGameCapture` 的平均绝对 RGB 差值分别为 day `75.060/78.218/65.048`、
sunset `66.635/52.206/49.320`、night `59.896/44.526/52.547`、cloudy `73.104/65.005/66.530`。

## 材质画像与 RmlUi 最终复核

`feat(material-profile): 发布可搬迁材质画像清单`（`d9ba170df`）将 8 条 GUID 规则的
`roomscene_chiyin_materials.json` 发布为包内资产，SHA-256 为
`76906d198ac3ef2036052b0a80146467c0afef9a32c2ac13664f7b1192748d89`。
公开夹具自动画像测试和 160 项 Python 导入器回归由 dispatch `14744`、`14749`、
`14763` 完成。`feat(ui): 输出 RmlUi 兼容的锚点样式`（`c235b625e`）将锚点偏移改为
百分比和边距声明，移除 RmlUi 不支持的 `calc()`、`object-fit` 和继承色值语法。

| 场景 | dispatch 号 | Animations | 动画帧 | UI draw calls | 首尾帧变化像素 | RCSS Syntax error |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| day | 14759 | 562 | 348 | 96 | 48,130 | 0 |
| sunset | 14760 | 562 | 348 | 96 | 45,851 | 0 |
| night | 14761 | 562 | 348 | 96 | 45,566 | 0 |
| cloudy | 14762 | 562 | 348 | 96 | 44,596 | 0 |

四时段截图位于 `tmp/material-profile-evidence/{day,sunset,night,cloudy}/capture/`，
运行报告为同目录的 `runtime.json`，像素诊断为
`tmp/material-profile-evidence/visual-regression-material-profile.json`。
定向 CTest dispatch `14764` 的四项测试全部通过。音频播放仍报告 `audioStarts: 0`，
该项继续登记为原生音频服务需求。

## HUD Sprite URI 实机复核

`feat(ui): 使用可搬迁 Sprite 资源 URI`（`1018c5b7b`）将编译器生成的 Image `src`
统一为 `assets:/<文件名>`，避免独立 Player 以工作目录解析相对路径。公开 UI 单测
dispatch `14768`、固定包增量编译 `14769` 和四时段 Player dispatch `14770`–`14773`
均通过。复拍后的日间截图已消除原先位于角色面部的两个黑色 HUD 占位，四时段均保持
`Animations: 562`、`animationFrames: 348`、`uiDrawCalls: 96`、0 个 RCSS Syntax error、
0 个脚本错误和 0 个呈现错误。全套 Python 回归 dispatch `14774` 通过 160 项，定向
CTest dispatch `14775` 的 `GameUiRenderer`、`GameUi`、`AnimationGraph` 和
`AnimationReplayChecks` 四项全部通过。

最新截图和报告仍位于 `tmp/material-profile-evidence/`，其中
`visual-regression-material-profile.json` 已按本次 URI 修复后的帧更新。
最新平均绝对 RGB 差值为 day `74.918/78.110/64.932`、sunset
`66.462/52.134/49.224`、night `59.752/44.500/52.442`、cloudy
`72.907/64.862/66.364`。这些数值仍反映原生 NPR、天空和曝光消费差异，
不作为完整画质收尾声明。

## 工程级运行时清单复核

固定包增量适配 dispatch `14780` 将 `project-data.azluadata` 和
`project-data-manifest.json` 发布到 `project/assets/`。`runtime-adapters.azluadata`
现在登记五个场景入口、四条 `next` 转场、1,554 个音频条目和 20 个主数据条目，
音频源统一为 `assets:/project-data.azluadata`，并保留 `music`、`ambient`、
`voice` 和 `sfx` 角色。

HUD 控件路由单测 dispatch `14777` 通过，工程级适配单测 dispatch `14778` 通过。
全套 Unity Python 回归 dispatch `14781` 通过 162 项，定向原生 CTest dispatch
`14782` 的四项测试全部通过。按钮 RML 已写入稳定的 `ui.click:<control-id>`
动作属性，场景切换、装饰切换和音频播放仍需要原生宿主消费这些数据契约。

## 主 HUD 挂载与点击回放复核

固定包增量适配 dispatch `14786` 清理了历史导出残留的 `azure.game-ui` 组件，
关卡现在只保留 `runtime-adapters.azluadata` 声明的一个主 HUD 挂载，避免 Player
随机加载旧 Canvas。完整 Unity Python 回归 dispatch `14791` 通过 162 项，定向
CTest dispatch `14792` 的 `GameUiRenderer`、`GameUi`、`AnimationGraph` 和
`AnimationReplayChecks` 四项通过。

独立 Player 点击回放 dispatch `14790` 使用固定包的 `unity-1860` 叶按钮。
`scroll-into-view` 返回边界 `[393.29, 106.4, 88, 88]`，随后点击步骤通过并返回
`clicked: unity-1860`。按钮 RML 的 `data-action="ui.click:unity-1860"` 已被
通用宿主命中。被后续 Canvas 层覆盖的按钮会按 RmlUi 命中测试返回不可交互，
这属于源层级遮挡诊断，不能伪造为点击成功。

本轮仍未宣称完整可玩收尾。`audioStarts` 仍为 0，装饰槽位、场景转场和计时动作
仍需要原生服务消费统一数据契约，四时段与 OriginalGameCapture 的 NPR、天空和
曝光差异也继续登记在 `A1-ENGINE-NEEDS.json`。


## HUD Sprite 路径复拍

复拍 dispatch `14794` 发现先前 `assets:/ui-sprite-*.png` 在 RmlUi 文件接口中被
当作操作系统路径，造成白色纹理占位。导入器现将 Canvas 图片写为相对同目录的
Sprite 文件名，关卡级资产仍继续使用 `assets:/`。新截图位于
`tmp/runtime-contract-evidence/day2/capture/frame_000000.png`，报告为 562 个动画、
348 帧、18 个活动骨骼、104 个移动顶点、48,551 个变化像素、0 个脚本错误和 0 个
呈现错误。`audioStarts` 仍为 0，音频播放桥接继续登记为原生消费项。


## CanvasGroup 状态继承与最终回归

导入器现按父子层级继承 CanvasGroup 的透明度、`m_Interactable` 和
`m_BlocksRaycasts`，公开夹具新增继承测试。完整 Unity Python 回归 dispatch `14801`
通过 163 项，定向 CTest dispatch `14802` 的四项测试全部通过，日志位于
`tmp/ctest-canvasgroup-final.log`。

Sprite 相对路径修复后的固定包截图位于
`tmp/runtime-contract-evidence/day4/capture/frame_000000.png`。截图仍显示源工程
运行时脚本尚未关闭的设置面板，这属于通用运行时状态服务缺口，不能通过聪音专用
名称过滤伪装为导入完成。


## 最终 HUD 点击复核

Sprite 相对路径和 CanvasGroup 状态发布后，独立 Player 点击回放 dispatch `14803`
仍通过。`scroll-into-view` 返回 `[393.29, 106.4, 88, 88]`，点击返回
`clicked: unity-1860`，验证报告为 `tmp/runtime-contract-click/validation.json`。


## UI 状态契约

固定包的 `runtime-adapters.azluadata.uiState` 现在登记主 HUD 控件清单、
CanvasGroup 透明度/交互/射线字段名，以及 340 个控件、2 个透明隐藏控件和 7 个
不可交互控件的数量。工程级适配单测 dispatch `14805`、完整 Python 回归 dispatch
`14807` 通过，CTest dispatch `14808` 四项通过。原生宿主可按该契约恢复默认面板
状态，当前尚未消费该状态的运行时脚本仍登记为开放需求。


最终固定包 `uiState` 点击回放 dispatch `14809` 通过，报告仍返回
`clicked: unity-1860`，验证文件保持在 `tmp/runtime-contract-click/validation.json`。


## 阶段四验收摘要

固定包路径保持为
`D:/Projects/FYP/Project/AzureRender/build/runs/20261227-225503-a1-uv-hull-project-6ef6bb`，
没有创建新的受管运行目录。当前包登记 562 个动画、13 组 RML/RCSS、1 个主 HUD
挂载、4 个装饰槽位、5 个场景、4 条转场、1,554 个音频条目和 20 个主数据条目。
完整 Python 回归 dispatch `14807` 通过 163 项，CTest dispatch `14808` 四项通过，
独立 Player HUD 点击回放 dispatch `14809` 通过。

日间截图和运行报告分别位于上述归档内的
`capture/frame_000000.png` 与 `runtime.json`。该报告为 `Animations: 562`、
`animationFrames: 348`、18 个活动骨骼、104 个移动顶点、56,580 个变化像素、
0 个脚本错误和 0 个呈现错误。
