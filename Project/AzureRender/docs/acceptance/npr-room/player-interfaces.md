# 玩家界面清单

## 房间与剧情

清单依据 Recovery Windows 1.17.3 的 `RoomScene.unity`。节点名按场景拼写保留。功能与存档覆盖见[功能矩阵](feature-matrix.md)，本表记录玩家实际看到的界面及可复查的画面范围。

| 玩家入口 | 源节点 | 当前画面证据及待验状态 |
| --- | --- | --- |
| 启动并进入房间 | `Boot`、`RoomScene` | 教学和主线回放均从项目启动关卡进入房间。启动页单独核对各阶段的图像与时间。 |
| 教学和主线对白 | `StorySystemUI/MessageWindow`、`TransparentButton`、`SelectionButtonsUI`、`AutoButton`、`SkipButton` | [剧情对白](dialogue-interface.md)登记点击推进、选项、自动播放和返回。跳过、字幕离场和同一源行的发行版画面待验。 |
| 房间交谈 | `room-voice-talk`、`room-choice-options` | [交谈字幕与回答](conversation-interface.md)登记休息阶段的三项回答、方向键焦点、语音字幕和返回笔记。 |
| 笔记、待办 | `TopIcons/IconNote_Button`、`IconTodo_Button`、`UI_FacilityNote`、`UI_FacilityTodo` | [入口对照](tool-entry-icons.md)登记常态与打开状态。[笔记面板](notebook-interface.md)登记纸面位置、选页、编辑与关闭。Recovery 独立程序还保存了待办面板的示例存档画面。 |
| 日历、习惯 | `IconCalender_Button`、`IconHabit_Button`、`UI_FacilityCalendar`、`UI_FacilityHabitTracker` | 三档房间常态参照含这两个入口。面板的月视图、日期及长列表分别核验。 |
| 剧情记录、位置、特殊功能 | `LeftIcons/IconStory_Button`、`IconLocation_Button`、`IconSpecial_Button` | 房间常态提供入口图，剧情记录有可执行的重播路径。锁定、解锁和列表离场需分别核对。 |
| 计时、预设及统计 | `UI_FacilityPomodoro`、`UI_FacilityPomodoroPreset`、`UI_FacilityStatistics` | Recovery 独立程序有正计时画面，计时操作和回声提示按房间现有动作对照。 |
| 音乐、播放列表及环境 | `UI_FacilityMusic`、`MusicPlayList`、`UI_FacilityEnviroment` | 发行版与 Recovery 常态画面含播放条。播放中、静音、列表选中及环境切换分别核验。 |
| 设置与计时提示音 | `UI_FacilitySetting`、`UI_TimerSoundSettingWindow` | [房间设置](graphics-interface.md)登记齿轮、常规与图形页、窗口模式、分辨率、帧率及返回。发行版和 Recovery 分别提供图形与分辨率画面。计时提示音及其余页签按各自入口核验。 |
| 隐藏界面、退出及确认 | `RightIcons/IconHide_Button`、`IconExit_Button`、`ExitUI`、`CommonDialogParent` | 房间工具栏提供隐藏和退出。隐藏后点击场景恢复。退出确认支持显式取消和点击面板外取消。 |
| 个人信息、等级、点数及布置 | `UI_FacilityProfile`、`UI_FacilityPlayerLevel`、`UI_FacilityPlayerPoint`、`UI_FacilityDecoration` | 房间线提供等级、解锁、剧情触发及书本布置菜单。界面接入使用同一组场景和存档操作。 |

## 参照类型

`Evidence/OriginalGameCapture` 是 Windows 发行版在 Steam 启动后的现有截屏。`Evidence/UiResolutionManual` 是 Recovery 编辑器的三档房间画面。`Evidence/final-standalone-*.png` 是 Recovery 独立程序的带窗口截屏。比较前分别确认客户区、显示缩放、语言、界面状态和输入焦点。只有状态与来源明确的画面参与对应项的验收。

## 累计房间的界面缺项

339 的房间与 337 的回看前截图使用同一份房间界面文档，SHA-256 为 `3830413e64e920465b2eb3310a8c27f96d214b56f345fa1039432aca1dd464b9`。通过该截图与 Recovery 的三档界面参照核对控件，结合源脚本核对动作。

| 功能 | 原作路径 | 累计房间待验范围 |
| --- | --- | --- |
| 隐藏界面与退出 | 右侧工具栏隐藏房间界面。退出确认支持确认、取消及点击外部，设施锁会收起确认框。 | 隐藏恢复、退出确认和设施锁已接入。原作的角色告别动画、退场转场和同状态布局仍待对照。 |
| 番茄钟预设 | `PomodoroPresetUI` 从档案读取五个槽位，由计时界面展开。 | 当前标为预设的按钮执行计时模式切换。预设列表、选用与冷开恢复待接入。 |
| 剧情跳过 | `FacilityStory` 分派教学跳过和普通剧情结束，普通剧情走 `ScenarioReader.EndStory` 的清理路径。 | 接入按钮与对应的完成规则，核对首次进入、回看、字幕和音源清理。 |
| 笔记与待办入口 | 右侧图标提供常态、高亮和选中状态，悬停显示本地化说明。 | 累计房间使用左上角英文文本键。工具入口的选中反馈、说明和三档定位待在累计包复验。 |

### 画面对照条件

原版书架窗景的隔离图 `Evidence/WindowMatrixIsolated/02-Books.png` 可见淡蓝光带和细粒子。累计房间的夜间书架样本可见书柜轮廓。待在同一窗景、天色、机位、角色姿态、分辨率及界面状态下对照窗外粒子、照明与衣摆轮廓。界面入口差距可使用同分辨率常态图单独核验。

## 339 累计包的实机复验

720p、800p、1080p 使用同一份 339 累计包与正式通关档案的独立副本。三档均核对客户区和渲染尺寸，走完五个启动场景，实测窗景、天色、笔记、次日到期待办的当日完成、计时结算、日历账本和第 43 曲的播放游标。每档进入房间时核对八类存档记录，三档分别采样坐姿、袜底位置和衣摆顶点。袜底高度采用世界坐标，坐姿与地面、椅面的接触仍需结合网格核对。29 项窗景与 390 态的逐项实播沿用房间线的单独验收。

720p 依次回看末章、首章和末章，每次退场后均可开启笔记并定位文本光标。三次退场的相机位置、旋转和观察目标一致。首章衣料音效两次推进至 1.61 秒，800p 的短程复验测得 0.08 秒。720p 两次末章及 1080p 的 `main_23` 待复验选定的衣料和椅响回调。1080p 已实播该章 11 行源语音。整组回看结束后的独立冷开待复验。逐档覆盖、跨章采样及运行边界见[实机复验收据](evidence/2026-12-05/room-batch-joint-l2.json)。

## 房间界面隐藏与退出

房间工具栏位于右下方。点击隐藏后，工具栏和房间面板一起收起，计时继续结算。再次点击场景恢复界面和工具栏焦点。新剧情进入设施锁时，工具栏收起，退出确认关闭。

打开退出确认后，焦点进入取消按钮。点击取消或面板外可回到房间，焦点返回退出按钮。确认按钮声明 `player-exit`，由当前 Player 请求关闭自身窗口，并走正常保存和资源卸载流程。独立笔记夹具可使用同一动作保存编辑中的草稿。

342 累计包在 720p、800p、1080p 均通过隐藏、恢复、笔记保存、两种取消和确认退出。三档在隐藏期间继续计时并入账。退出后资源统计均为零。1080p 末章退场后的八类档案记录一致，下一进程的独立冷开在房间加载阶段达到时限。冷开选播第 43 曲仍需复验。

1080p 回看使用每秒 12 帧的固定渲染步长。首章实测 `RubbingClothes2` 至 1.61 秒、`RubbingClothes3` 至 1.30 秒。第 23 章播放 19 行语音，306 条动作事件均属于空闲片段 0。源行 669 的动作 600 已登记为片段 243，实际回放待复验动作进入。末章退场测得片段 35、34、18，实测事件没有派发所选的衣料与椅响。末章开头的源动作也需单独核对。逐档结果见[工具栏与回看收据](evidence/2026-12-05/room-toolbar-exit-l2.json)。
