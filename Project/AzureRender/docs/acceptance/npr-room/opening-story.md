# 教学与第一章剧情命令

> 状态为 P3 局部验收。原语音、字幕、分支、等级门槛和章节进度接入房间启动路线。场景状态、动作和完整特效使用剧情画面对照验收。

教学组 `tutorial_01` 有 90 条命令。第一章 `main_01` 有 20 条命令，等级门槛为 2。两组共使用 25 种命令、33 段原语音和七种语言的原文。命令按原表行序执行，分支目标通过组内命令标识定位。标题、对白、选项、等待、角色动作参数和原语音时长均从资源表读取。

[房间剧情界面](dialogue-interface.md)登记桌面对白、选项、自动播放及其装配契约。

## 剧情控制

脚本管理文本出现前的延迟、手动与自动继续、选项、脚本手势及等待。教学选项保留本轮查看状态，同一选项可再次查看。原指令的延迟传给画面事件执行端。教程使用的脚本继续事件独立于对白翻页。

`room-unlocks` 版本 1 保存已完成剧情组。写入保留同槽环境购买和其他字段。写入失败保留完成状态以便重试。剧情记录回放使用已完成章节，读取过程保留原进度。

## 回放证据

Lua 脚本使用编译后的源组执行两条完整路线。两条路线各覆盖三个教学功能介绍、重复查看、五次显示选项菜单、脚本继续和第一章 10 段对白。最终选项分别到达源行 80 和 83。两条路线均验证等级 1 时第一章锁定，升到等级 2 后可进入，并核对两条完成记录与既有购买。选项文本、原音频时长和源行身份使用实际内容，呈现回调由脚本夹具提供。

本机 `source-lock/room-opening-chapters.json` 的 SHA-256 为 `b40c0dba2fbd32f3014a2e5763decac3994bb01d5bc73ff18ff895fd911de95e`。两次独立编译的摘要一致。原生回放按房间灯光、窗景、道具、角色动作和剧情特效验收。

## 语音与字幕

本机 `room-opening-voices-verified` 挂载 33 段原始语音，逐段核对 SHA-256。字幕按原 `TalkSpeedData` 读取七种语言的基础字符间隔。日语、简体中文和繁体中文为 0.13 秒，英语、葡萄牙语和俄语为 0.02 秒，韩语为 0.05 秒。快速显示的基础间隔为 0.01 秒。

### 教学语音分支与冷开

窗口 248 在常规房间的独立副本中回放教学。
两条分支各播放 22 段语音，分别到达源行 80 和 83。
首轮写入教学完成记录。冷开后从章节日志重播，档案摘要和写入时间保持一致。

两条路线均可回到笔记入口。
正计时结算升到等级 2，第一章正常起播源行 96。
剧情模拟按 12 步每秒推进，语音按设备播放游标等待。
公开回放解码两段合成音，回房和进度确认待复验。
[教学语音收据](evidence/2026-12-04/room-mounted-voice-l2.json)

窗口 255 在公开房间复演原创分支。
两段合成音完成解码，回房后可打开章节日志。
完成记录写入同一档案。[公开语音回房](evidence/2026-12-04/room-ending-commands-l2.json)

```powershell
python -B -m tools.npr_room.test_mounted_room_voice_player --player $player --room $playableRoom --registered $registeredVoices --resources $resources --chapters $chapters --inventory $storyInventory --warm-cache $cache --output $replay
```

原生任务 1810 通过房间内按钮分别触发教学源行 30 和第一章源行 96，日志记录两段对应的原 OGG 文件。由简体中文切换到俄语时，语音启动计数保持为 1，语言设置写入测试档。字幕框内有 4,123 个像素改变，进入第一章样本时有 4,286 个像素改变。图片和 `dialogue-replay.json` 位于挂载目录的 `validation/`。任务 1811 使用两个独立 Player，回归了多行笔记、排序、删除、重开和未来版本保护。

## 房间输入与章节解锁

任务 1814 使用两个独立的原生 Player。第一个进程完成教学，通过画面中的角色点击继续脚本，依次选择三个工具介绍，播放 22 段原语音并写入教学完成记录。第二个进程从同一测试档启动，通过实际正计时结束动作升到等级 2，解锁第一章，播放 10 段原语音并写入第一章记录。等级 1 在两个进程中均锁定第一章。两个进程正常关闭后，缓冲区和图像的分配计数均为零。

原生关卡挂载相同的房间和原语音。剧情呈现端打开对应的笔记或待办面板，执行[单色噪声指令](opening-effects.md#剧情噪声时序)，并记录其他效果命令。自动播放、文本按钮和剧本点击入口由房间界面接收。验证记录、截图和日志位于 `room-opening-voices-verified/validation/`。

## 剧情音乐

第一章使用源行 90 的 `NEWings`，目标音量为 0.6。教学重播使用源行 0 的 `Nostalgia`，目标音量为 1。两段音乐从曲首循环，默认淡入时间为 1.5 秒。脚本测试覆盖音量变化、结束淡出、歌单位置恢复和手动暂停保留。

原生任务 1829 使用两个进程再次完成 32 段语音与等级解锁回放。首次教学期间仅加载房间歌单。第二个进程依次加载房间歌单、第一章音乐和教学重播音乐。教学重播的音乐开始后，两个章节的完成记录均保留。

音乐采用原 OGG 文件，文件摘要与音乐清单一致。回放记录和日志位于 `room-opening-voices-verified/validation/opening-route-music/`。场景淡化和混音总线按原版场景对照验收。

## 常规房间入口

`build_story_room` 将剧情输入、音源和界面装配进常规房间，启动入口保持为 `boot.azurelevel`。房间直接使用计时脚本的当前等级和语言。计时或其他角色语音进行时，剧情入口暂不可用。播放剧情期间，房间输入交由剧情界面和语言选择。教学提示高亮对应的计时器、笔记或待办入口，各持续 3.5 秒。

装配清单记录源数据、房间关卡、计时脚本和界面文档的摘要。原始语音和音乐按文件核对。复验使用独立存档目录，依据剧情完成记录、计时进度和实际载入的音频验证正常入口。

任务 1847 从开机画面启动两个独立 Player。首次教学的 22 段原语音及第一章的 10 段原语音均按源行序播放。回放核对剧情期间的计时快捷键、剧情结束后的笔记入口、正计时升至等级 2 后的章节解锁，以及教学重播音乐。两次启动均通过关卡、脚本、界面和退出检查。运行记录和截图位于本机 `room-opening-playable/validation/opening-route/`，回放报告 SHA-256 为 `41c0bcefd941933f13435fc11364a7f6570b21a3e4dfe197ce6b6b70686f132d`。

任务 1848 使用同一房间核对中文多行笔记、排序、删除、重开和存档版本保护。报告位于本机 `room-opening-playable/validation/notes-replay.json`。

[开场书本布置](opening-book-layout.md)登记教学与第一章的场景状态和恢复规则。
[开场身体动作](opening-body.md#常规剧情入口)登记两章的原动作选择和待机恢复。
[开场桌面姿态](opening-desk.md)登记教学准备段的键盘、报告本及课本状态。

## 统一房间剧情入口

统一房间通过 `Harbor Lights` 开始原创短章。
字幕和分支选项沿用 ScenarioReader 的动作与推进规则。
章节完成后写入 `room-unlocks`，可通过章节记录重播。

L1 从正式项目的移动副本点按开场与码头分支。
RmlUi 测试核对字幕、章节存档重读及重播入口。
独立 Player 通过项目校验。
[统一房间剧情收据](evidence/2026-12-03/room-scenario-reader-l1.json)

### 分支与章节日志回达

《Harbor Lights》提供码头和瞭望台两条分支。
首次完成写入版本 1 的章节账本，冷开后通过章节日志选择另一条分支。
重播保持账本内容及写入时间。每次结束均可返回房间续写笔记并操作计时。
[原生回放收据](evidence/2026-12-04/room-story-navigation-l2.json)

```powershell
python -B tools/npr_room/test_room_profile_player.py --story-navigation --player $player --project $roomProject --resource-root $resources --output $storyReplay --warm-cache $warmCache --seed-profile $seedProfile
```

## 复验

```powershell
python -B -m tools.npr_room.story_chapters --source $unitySource --inventory $storyInventory --audio-catalog $audioCatalog --audio-probe $nativeAudioReport --output $chapters --lua-output $chapterScript
python -B -m unittest tools.npr_room.test_story_chapters
python -B -m tools.npr_room.story_dialogue_room --room $bodyRoom --output $dialogueRoom --source $unitySource --chapters $chapters
python -B tools/npr_room/test_story_dialogue_player.py --player $player --room $dialogueRoom --resource-root $runtimeResources --chapters $chapters --output $replay
python -B tools/npr_room/test_story_player.py --player $player --room $dialogueRoom --resource-root $runtimeResources --chapters $chapters --inventory $storyInventory --output $routeReplay
python -B -m tools.npr_room.build_story_room --room $dialogueRoom --chapters $chapters --inventory $storyInventory --output $playableRoom
python -B tools/npr_room/test_story_player.py --normal-room --player $player --room $playableRoom --resource-root $runtimeResources --chapters $chapters --inventory $storyInventory --output $normalRoomReplay
```

Lua 5.4 按顺序加载 `story-progress.lua`、`story-reader.lua`、编译后的剧情程序与 `story-opening-routes.lua`，以同一个程序块执行。
音乐测试按顺序加载 `assets/story-music.lua` 与 `tests/story-music.lua`。
房间输入与教学提示测试按顺序加载 `assets/story-room.lua` 与 `tests/story-room.lua`。

## 原创剧情语音恢复

可选语音失败时，字幕保持逐字显示。
声明的音频时长结束且文字完整显示后，可继续对话。
下一条对话重新尝试当前音源。

队列 2379 使用原创文本和测试音验证两个 Player。
损坏语音期间，提前继续被拒，字幕完成后可保存进度。
修复语音后可继续播放，重开后进度累计至三次。
两个进程无脚本错误，通过 Vulkan 校验及退出释放。
[剧情恢复报告](evidence/2026-11-21/dialogue-voice-failure/verification.json)保留时间线和输入结果。

### 整合房间语音回放

批次 3833 通过整合房间启动链加载原创语音测试。
首句遇到截断的 WAV，字幕按声明时长继续。
提前点击可以加快显字，已读记录在交谈结束时提交。
下一句成功播放，交谈结束后可打开计时音效面板。
Player 退出时，活动缓冲区和图像均归零。
[语音回放收据](evidence/2026-12-02/room-story-voice-release.json)保存输入摘要和结果。

```powershell
python -B -m tools.npr_room.build_story_room --room $integratedRoom --refresh-dialogue
python -B tools/npr_room/test_integrated_story_voice_player.py --player $player --room $integratedRoom --resources $resources --output $storyVoiceReplay
```

## 主线第二至第五章

常规房间按原主表集数装配剧情与回看按钮。
在剧情编译命令中使用 `--through-main-episode 5`。
生成的项目经启动场景进入房间。
等级、章节顺序与已读列表共同决定可用入口。

[批次 2546](evidence/2026-11-25/main02-05/verification.json)覆盖五个独立 Player。
测试档已读教学与第一章，等级 2 时第二章入口锁定。
实际计时结算升到等级 3，第二章按钮出现。
第三至第五章分别使用具有原等级的测试档。
四章按顺序播放 54 行原语音，并写入原章节标识。
第五个进程从聊天记录重播第五章，已读列表保持一致。

此项覆盖常规入口、声音、完成记录和重开。
四章各自的姿态、布置及画面仍按原版逐项对照。

[主线批次 2564](evidence/2026-11-25/main02-05/main-verification.json)使用重新生成的章节与房间，复测四章的 54 行原声和第五章冷启动回看。回放按存档槽的共享锁读取完成记录，五个进程均通过 Vulkan 校验，退出后缓冲区和图像计数为零。五份退出日志均记录缺少日历方法 `save_open_diary`，生成器修正交付后用相同场景和档案复验。

## 主线第六至第十二章

在剧情编译命令中使用 `--through-main-episode 12`。
常规房间按原集数装配已读回看入口，每页最多六章。
第六章以等级 6 的临界测试档开始。
一次正计时结算升至等级 7，随后出现章节入口。
第七至第十二章逐次使用达到原等级的测试档。
七章分别写入原版剧情组标识。

第六、七、八、十和十二章使用原环境声命令。
风铃、烟花、斑鸠、小雨、蛙鸣和鲸声均按原音源播放。
第十章的雨声和蛙鸣各有独立音源。
淡入历时 1.5 秒，章节结束后释放声音。
各章的窗景、姿态、布置和后处理画面仍待逐项对照。

[回放收据](evidence/2026-11-25/main06-12/verification.json)列出 106 行原声与六处环境声。
批次 2555 通过七章首次阅读，在重开时发现末章按钮无法点击。
批次 2563 读取同一已读档，验证三页列表的双向翻页。
从第三页点击第十二章后，Player 播放首句原声。
退出再读存档，原已读列表完整。

[主线批次 2568](evidence/2026-11-25/main06-12/main-verification.json)使用同一章节目录，定向复测第十至第十二章、独立环境声和第三页回看。退出阶段的 Lua 诊断逐进程记录。

## 日历翻月与关闭

[主线批次 2575](evidence/2026-11-25/main31-level/main-verification.json)复用批次 2564 和 2568 的 Player、章节数据及已读档副本。两个房间切到上月后返回，月份标题与日期网格的像素均恢复。正常关闭时原有日历 Lua 警告归零，已读数据保持一致，退出分配归零。

## 主线画面群组扰动

`DirectionAdjustAllUnstable` 同步调节故障、画面偏移、黑场、单色噪声和色差的扰动强度。指令沿用剧情的延迟时间和各效果自身的显示比例。每次调节从触发时的强度开始，章节结束、取消和离开房间后恢复为零。

源剧情解析器将 `isSine` 作为无法识别的缓动名称，按线性推进。数值 `0` 对应默认的二次缓出。时长为零时，在触发帧直接设置目标强度。

带群组指令的章节使用 `build_story_room --noise-timeline` 读取原始 64×1 RGBA 曲线并登记其摘要。单色噪声以渲染时钟对曲线红通道进行线性循环采样，用扰动强度调节噪声透明度。其余四种效果由各自的房间装配工具登记。

原始章节目录编译至第 31 章，共登记九条群组指令。公开房间通过两场景 Player 回放核对五个组件的中间值、取消、切场和资源释放，并通过画面对照核对单色噪声的透明度。原版第 24 至第 31 章仍待逐章实机复核。[验收收据](evidence/2026-12-04/room-story-instability-l2.json)
