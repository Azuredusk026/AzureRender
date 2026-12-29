# 房间交互与回放验收

## 启动与范围

双击本机 `D:/Projects/FYP-coordination/FINAL_LAUNCH/Room.lnk`，按启动、资源加载、入口、过渡、房间的顺序进入主镜头。独立演示档为 35 级，已完成主线第 32 章，初始窗景为 `room-default`，时段为夜晚。后续启动读取该会话自己的进度。旧会话和参考工程单独保留。

安装目录为 `build/current/room-ui401`。本机的参考图集、字体、语音和视频随演示环境保管，仓库记录组装规则、测试与回放数据。角色和光照分别使用动作与光影专项的资源。

## 交互条件与实现

| 功能 | 触发条件与处理 | 源码 |
| --- | --- | --- |
| 曲库 | 剧情解锁会改变列表长度。滚动行按曲目编号绑定，筛选可见项后沿用原播放顺序和存档。第 35 项《Without You》要求完成 `main_32`。 | [曲库组装](../../../archive/npr_room/room_music_browser.py)、[列表样式](../../../examples/npr-room/assets/music-browser.rcss) |
| 时钟与日历 | 空闲时可切换番茄钟和正计时，运行时显示结束操作。日历位于侧栏，图集选择器须命中 `#opening-room-facilities` 下的控件。 | [面板组装](../../../archive/npr_room/room_utility_panels.py) |
| 环境与窗景 | 29 项按编号分为四组。组装时检查缺项和重号，运行时按剧情、积分与日期判定可用性。环境面板位于左侧，语音字幕在菜单打开时上移并透传点击，避免与右侧功能栏和选项争用输入。 | [分组数据](../../../examples/npr-room/assets/room-window-sections.json)、[面板样式](../../../examples/npr-room/assets/room-utility-panels.rcss) |
| 图形与常规设置 | 帧率、窗口大小和垂直同步在图形页操作。面板读取运行时状态并提供帧率复位。 | [面板组装](../../../archive/npr_room/room_utility_panels.py) |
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

[时间表](../../../examples/npr-room/tests/room-ui-routes.json)提供 `ui`、`sky`、`chair`、`window`、`props` 五条路线。[回放编译器](../../../archive/npr_room/room_ui_replay.py)保留原按键，只在回放副本里为尚无按键的界面动作分配空闲键。事件由 [Player 回放读取器](../../../src/runtime/GameInputReplay.hpp)处理，等待房间加载后按每秒 24 帧发送按下和释放。入口、加载和过渡的实际耗时会影响采集帧数。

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

本机 `D:/Projects/FYP-coordination/FINAL_LAUNCH/demos` 中的 `02_congyin_room_hud.png`、`02_congyin_room_graphics.png`、`02_congyin_room_windows.png` 左侧为参考画面，右侧为实机。主镜头构图、人物姿势、桌面陈设和光影仍有差异。画质等级、分辨率缩放、账号与公告尚未接入。

## 环境面板与预设

在曲库和工具面板组装后执行一次环境面板组装。`$assets` 为本机参考工程的 `UnityProject/ExportedProject/Assets` 目录。组装器比对图集摘要、精灵编号、方向和边界，将左下角原点的纹理矩形换算为界面使用的左上角原点坐标。47 个区域由 28 项环境声、29 项窗景和锁定标记共享。

```powershell
python -B -m tools.npr_room.room_environment_grid "$run/ui-room" "$assets" "$run/environment-room"
python -B -m tools.npr_room.test_room_environment_grid --lua $lua
```

[图标映射](../../../examples/npr-room/assets/environment-icons.json)保留目录编号。环境声编号跳过 5 和 6，解锁条件仍取自原目录。[面板组装器](../../../archive/npr_room/room_environment_grid.py)将名称、锁定标记和图标分别放入按钮子节点，文字刷新只替换名称。两个列表分别接收滚轮，紫色标记选中项，绿色标记正在播放的声音。锁定项展示剧情或积分条件。

[预设控制器](../../../examples/npr-room/assets/environment-presets.lua)按参考场景中的五个按钮分配独立存档槽。选择“保存”后点编号写入窗景、时段、各声源的音量和静音状态，直接点编号恢复。读取时复查解锁条件，失败时尝试恢复已写入的窗景与时段。跨槽写入缺少进程中断时的原子性。参考实现的覆盖确认、未保存提示和切换动效仍有差异。

`grid3-interact-{720,800,1080}.json` 和 `grid3-cold-{720,800,1080}.json` 记录三档验证。每档均保存樱花、夜晚与电台杂音组合，修改后读回，再用新进程核查 14 个存档槽。曲库、环境声和窗景的滚动条均从起点滚到底端并回到原像素位置。`grid4-interact-720` 和 `grid4-cold-720` 额外核查音量控件的整行布局。图标对照见 `grid-preview/02_congyin_room_windows.png`，同一预设在 `grid4-interact-720/preset.png` 显示“已应用”。

`night-preview/film-verified.json` 记录发布成片的分段与解码结果。启动、桌面、跨时段窗景和玩法分别使用 `night-boot`、`night-desk`、`night-sky` 和 `night-ui`。白天的角色和道具特写使用同一动作版本的独立实录。首轮签收的界面文件、清单、报告与媒体备份位于 `signed-5a58191e`。

启动脚本在进入过渡页时读取语言，加载与取消提示使用房间的中文字体回退。剧情对话的自动播放开关分别绑定普通和选中标签，两项都按简繁中文显示。系统返回的加载错误详情保留原文。

## 夜间合并与响应时间

夜间灯组和环境预设共用 `window-time.lua`，组装时保留时段读回逻辑。`night-receipt.json` 记录 10 项资源，安装清单有 4,498 项。`night-launcher-result.json` 记录快捷方式启动 1280 × 720 窗口并正常退出。`gridnight-interact-{720,800,1080}.json` 和 `gridnight-cold-{720,800,1080}.json` 记录此版本三档交互、预设、滚轮与 14 个存档槽复验。

800p 首测停在资源加载阶段，1080p 首测在过渡页提交至首条材质日志之间间隔 119.74 秒。两次超时均发生在界面就绪前。六次复测从首条日志到房间提交为 47.41 至 53.94 秒。日志可定位超时阶段，缺少足以判断机器负载或存储争用的同期数据。

`night-latency/results.json` 记录安装版在 720p、60 帧上限下的窗口测试。每种状态采样六组，每组等待 30 帧。单帧平均耗时的组间中位数分别为待机 18.27 毫秒、曲库 17.69 毫秒、笔记 18.15 毫秒、环境面板 17.71 毫秒、计时 17.82 毫秒。八次窗景切换的输入回执用时 16.83 至 34.20 毫秒。[存档测试](../../../archive/npr_room/test_story_player.py)每 250 毫秒检查一次，读到目标存档的时间包含检查间隔。实机接缝检查仍发现回座、转笔、喝水和读书等片段的姿态跳变，需单独验证动作过渡。

## 第 32 章特效核查

第 32 章开场依次指定单色噪声、百叶窗黑场和延迟的画面错位。[黑场着色器](../../../shaders/opening_blackout.frag)按 8 倍与 16 倍频率对坡度纹理采样，将两次结果与场景颜色相乘。安装版 `opening-blackout-ramp.png` 与参考工程的 `t_glitch_ramp.png` 解码后 RGB 像素一致。

`trace32.json` 记录 `integrated-interact-1080/story.png` 中横坐标 120 至 624、纵坐标 216 至 359 的采样结果。绿色与蓝色之差同预测纹理的相关系数为 0.878，排除整周期后错行采样的最高相关系数为 0.092。此结果支持绿块来自黑场纹理。原版同一时刻的亮度、覆盖范围和时序尚待逐帧核对。原生着色器对照见[开场特效验收](opening-effects.md)。

## 动画接口与文章选题

[动作组装](../../../archive/npr_room/room_seated_actions.py)将动作表接入现有输入与角色控制。空闲且没有对话时，F5 至 F10 依次触发窗扇、离座、喝水、读书、转笔和凝视。通用动画图可按以下边界接管。

- 状态节点接管 `setHeroineState`、`seatedBusy` 的进入、打断、混合和结束恢复。
- 事件轨接管 `seatedChairEvent` 与 `batch.dispatch(event)` 的起始帧去重，统一角色、转椅、窗扇和手持物的时序。
- 约束轨描述道具锚点、视线目标和权重，保留脚本对状态、表情和动作名的调用。

可拓展文章题材包括解锁列表中的稳定曲目编号、跨分辨率滚轮与存档回归、加载等待与确定性输入回放、角色和道具共享事件轨的起始帧处理。
