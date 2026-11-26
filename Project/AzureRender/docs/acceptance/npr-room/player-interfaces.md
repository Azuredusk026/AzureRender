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
| 隐藏界面、退出及确认 | `RightIcons/IconHide_Button`、`IconExit_Button`、`ExitUI`、`CommonDialogParent` | 常态参照含按钮。退出确认、取消、隐藏后恢复和焦点转移另需实际输入及同状态帧。 |
| 个人信息、等级、点数及布置 | `UI_FacilityProfile`、`UI_FacilityPlayerLevel`、`UI_FacilityPlayerPoint`、`UI_FacilityDecoration` | 房间线提供等级、解锁、剧情触发及书本布置菜单。界面接入使用同一组场景和存档操作。 |

## 参照类型

`Evidence/OriginalGameCapture` 是 Windows 发行版在 Steam 启动后的现有截屏。`Evidence/UiResolutionManual` 是 Recovery 编辑器的三档房间画面。`Evidence/final-standalone-*.png` 是 Recovery 独立程序的带窗口截屏。比较前分别确认客户区、显示缩放、语言、界面状态和输入焦点。只有状态与来源明确的画面参与对应项的验收。
