# 房间交互与回放验收

## 启动与范围

双击本机 `D:/Projects/FYP-coordination/FINAL_LAUNCH/Room.lnk`，按启动、资源加载、入口、过渡、房间的顺序进入主镜头。独立演示档为 35 级，已完成主线第 32 章，初始窗景为 `room-default`，时段为夜晚。后续启动读取该会话自己的进度。旧会话和参考工程单独保留。

安装目录为 `build/current/room-ui401`。本机的参考图集、字体、语音和视频随演示环境保管，仓库记录组装规则、测试与回放数据。角色和光照分别使用动作与光影专项的资源。

## 交互条件与实现

| 功能 | 触发条件与处理 | 源码 |
| --- | --- | --- |
| 曲库 | 剧情解锁会改变列表长度。滚动行按曲目编号绑定，筛选可见项后沿用原播放顺序和存档。第 35 项《Without You》要求完成 `main_32`。 | [曲库组装](../../../tools/npr_room/room_music_browser.py)、[列表样式](../../../examples/npr-room/assets/music-browser.rcss) |
| 时钟与日历 | 空闲时可切换番茄钟和正计时，运行时显示结束操作。日历位于侧栏，图集选择器须命中 `#opening-room-facilities` 下的控件。 | [面板组装](../../../tools/npr_room/room_utility_panels.py) |
| 环境与窗景 | 29 项按编号分为四组。组装时检查缺项和重号，运行时按剧情、积分与日期判定可用性。环境面板位于左侧，语音字幕在菜单打开时上移并透传点击，避免与右侧功能栏和选项争用输入。 | [分组数据](../../../examples/npr-room/assets/room-window-sections.json)、[面板样式](../../../examples/npr-room/assets/room-utility-panels.rcss) |
| 图形与常规设置 | 帧率、窗口大小和垂直同步在图形页操作。面板读取运行时状态并提供帧率复位。 | [面板组装](../../../tools/npr_room/room_utility_panels.py) |
| 语言 | 笔记、待办、日历、窗景和设置根据选定语言更新。 | [窗景词条](../../../examples/npr-room/assets/room-window-labels.lua) |

## 回放与测试

在 `Project/AzureRender` 下运行。以下命令使用项目 Python 环境，`$run` 指本次独立运行目录，输出子目录须为空缺路径。第一条命令仅组装界面，第二条从含动作和光照的已安装房间生成回放副本。两者可单独执行。

```powershell
python -B -m tools.npr_room.room_music_browser build/current/room-unified/room "$run/ui-room"
python -B -m tools.npr_room.room_ui_replay build/current/room-ui401/session/room "$run/ui-replay" ui
$lua = "build/current/room-ui401/session/runtime/bin/lua.dll"
python -B -m tools.npr_room.test_room_music_browser --lua $lua
python -B tools/npr_room/test_pomodoro_runtime.py --lua $lua
```

[时间表](../../../examples/npr-room/tests/room-ui-routes.json)提供 `ui`、`sky`、`chair`、`window`、`props` 五条路线。[回放编译器](../../../tools/npr_room/room_ui_replay.py)保留原按键，只在回放副本里为尚无按键的界面动作分配空闲键。事件由 [Player 回放读取器](../../../src/runtime/GameInputReplay.hpp)处理，等待房间加载后按每秒 24 帧发送按下和释放。入口、加载和过渡的实际耗时会影响采集帧数。

通过调度器启动 Player，指定副本内的 `project.azureproject` 和 `--game-actions` 对应的 `actions.json`，使用 `--fixed-frame-step --capture-fps 24`，资源根目录指向安装目录下的 `session/resources`。为 `--save-root` 准备独立演示档。界面路线需要已解锁的曲库、主线回看记录、两篇笔记和含任务的清单。录制时同时指定 `--capture-dir` 和 `--capture-frames`。回放仅描述输入，机位和存档由采集任务提供。

## 实机记录

本机运行记录位于 `build/runs/20261212-133231-room-ui401-interactions-57c9d6`。以下路径相对该目录。

| 检查 | 证据与结果 |
| --- | --- |
| 交互与冷开 | `integrated-interact-{720,800,1080}.json`、`integrated-cold-{720,800,1080}.json` 覆盖 1280 × 720、1280 × 800、1920 × 1080。六个进程均正常退出。每档核对 12 个存档槽，曲库和窗景均用窗口滚轮往返。 |
| 音频和剧情 | 规则测试覆盖 32 章，曲库从 42 首开放至 43 首。实机回看第 2、14、32 章。`final-epilogue/result.json` 记录 35 级后日谈按顺序解码 1033 至 1045 的 13 段语音及完成标记。 |
| 动作与启动 | 三档检查后更新了角色衣物网格。成片、后日谈与 `launcher-result.json` 的快捷方式验证使用最终网格。五条路线的按键映射和事件与实录逐项一致。 |
| 画面对照 | 设置、曲库和窗景的初测图在 `review-interact-800/{settings,library,sky}.png`，复测图在 `integrated-interact-720/{graphics-saved,library,sakura}.png`。两组窗口尺寸不同，供核查布局与选项。 |
| 成片 | `film-verified.json` 记录 1280 × 720、24 帧每秒、59.125 秒、1,419 帧全量解码。分段采集后剪辑，音轨由项目内音乐、语音和音效按回放时点混合。 |

本机 `D:/Projects/FYP-coordination/FINAL_LAUNCH/demos` 中的 `02_congyin_room_hud.png`、`02_congyin_room_graphics.png`、`02_congyin_room_windows.png` 左侧为参考画面，右侧为实机。主镜头构图、人物姿势、桌面陈设和光影仍有差异。窗景使用两列文字。画质等级、分辨率缩放、账号与公告尚未接入。启动和剧情仍有部分英文。第 32 章存在黑场和噪声演出，局部色块的来源待核实。

## 动画接口与文章选题

[动作组装](../../../tools/npr_room/room_seated_actions.py)将动作表接入现有输入与角色控制。空闲且没有对话时，F5 至 F10 依次触发窗扇、离座、喝水、读书、转笔和凝视。通用动画图可按以下边界接管。

- 状态节点接管 `setHeroineState`、`seatedBusy` 的进入、打断、混合和结束恢复。
- 事件轨接管 `seatedChairEvent` 与 `batch.dispatch(event)` 的起始帧去重，统一角色、转椅、窗扇和手持物的时序。
- 约束轨描述道具锚点、视线目标和权重，保留脚本对状态、表情和动作名的调用。

可拓展文章题材包括解锁列表中的稳定曲目编号、跨分辨率滚轮与存档回归、加载等待与确定性输入回放、角色和道具共享事件轨的起始帧处理。
