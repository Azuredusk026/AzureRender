# 角色空闲语音

> 状态为 P3 局部验收。空闲单句回应的原声音频、简体中文字幕和结束时序通过独立 Windows Player 回放。

原版 `ReactionTalkSelector` 使用 23 个普通空闲回应。每条回应以源剧情组和 `LocalizationMaster` 身份定位语音，在来源报告登记语言文本、原音频 GUID、采样长度和表情参数。编排工具可选七种源语言，房间验收使用简体中文。

计时处于空闲时可从房间的对话按钮触发回应。选择池每轮使用各回应一次，换轮时避开上一条。播放期间的重复输入保持当前回应。字幕与原语音同时开始，播完后按原参数停留一秒。

角色模型的点选命中、休息时段和特殊动作按各自入口验收。

## 回放

共享队列任务 1716 使用两个不同的原版语音，确认播放期间重复点击只触发一次，字幕收起后可触发下一条。Player 共启动一个背景音乐音源及两个语音音源。脚本时钟用例遍历全部 23 条回应，并检查停留时间和换轮顺序。

任务 1717 完成 850 帧整合回归，两次进房正常启动音乐，原版提示音播放五次，角色动作序列为 `[0, 1, 0]`。

| 证据 | SHA-256 |
| --- | --- |
| 语音来源报告 | `ae7bffd6da3af1e81226a7e1dc01d666c91f44a439d438fbc9ef21cb718a5e70` |
| 独立 Player 回放 | `e4ef743e3c48e44952c3aba2f9b2b870ed4daee51e7a26ca089c4ec752392551` |
| 房间回归 | `b22836c06241b69c0954995714437d6e4c22a1bb7cadd1a4a5860c349f5ee5e1` |
| 字幕画面 | `86d3da52c539d2bae6a79a8dd3bc48de6dc01801aa0f4f8e803d2b6ab75c6a84` |

本机工程位于 `assets_private/npr-room-dev/room-voice`，画面位于 `reference-preview/room-voice.png`。

## 复验

```powershell
python -B -m tools.npr_room.build_voice_room --room $ambientRoom --output $voiceRoom --source $unitySource --inventory $storyInventory --audio-catalog $audioCatalog --audio-probe $nativeAudioReport --language ZhHans
python -B tools/npr_room/test_room_voice_player.py --player $player --project $voiceProject --resource-root $resources --output $voiceReplay
python -B tools/npr_room/test_room_startup_player.py --player $player --project $voiceProject --resource-root $resources --output $roomReplay --expect-heroine --expect-music
```

## 工作计时中的交谈

工作阶段的交谈按钮连接 23 组通用回应和四个时段各 5 组回应。
每次点击使用本地时间，晨间为 6 时至 11 时前。
午间至 17 时前，傍晚至 20 时前，其余时间属于夜间。
通用组和当前时段均有剩余时，以相同概率选择一组。
一组用尽后使用另一组。两组用尽后重新洗牌。
时段切换保留各组在当前会话中的使用位置。

批次 2576 在夜间启动工作计时并反复点击交谈。
23 组通用回应和 5 组夜间回应均播放一次。
第二个 Player 重开后重新开始计时并播放原声。
批次 2588 的三个 Player 分别核对晨间、午间和傍晚各 5 组原声。
各进程使用指定时区，同一房间工程按进程本地时间选取原声。四个时段边界另有 Lua 检查。
本项覆盖交谈按钮、原声和本地时段选择。
角色网格点选、口形和逐句动作继续单独验收。
原版暂停操作保留工作类型，批次 2579 验证暂停时的交谈。
[回放收据](evidence/2026-11-25/working-click/verification.json)记录三次进程的原组、行号及音频标识。

对已装配的私有房间使用 `tools.npr_room.build_work_voice_room`。
参数为房间、输出目录、导出工程、剧情清单、音频目录及解码报告。
新建语音房间时，`tools.npr_room.build_voice_room` 同时装配工作对白。

[主线批次 2584](evidence/2026-11-25/working-click/main-verification.json)使用已修复日历的房间和同一 Release Player，复验夜间暂停计时后的第 1694 行原声。

## 休息计时中的交谈

番茄钟进入休息阶段后，交谈按钮连接休息对白。
通用池含 20 组，午间池含 5 组，夜间池含 11 组。
工作和休息的抽取顺序分别保留。
暂停休息计时仍可交谈。

晨间有 10 组，傍晚有 5 组，其中五条对白使用计时语音命令。
普通文本采用源行的等待和停留时间。计时语音命令按角色动作的提示点发声，并等待语音和身体动作结束。
封存房间使用 `build_work_voice_room --phase break` 装配休息对白。

批次 2585 通过工作切换到休息，按原声身份核对 20 组通用和 11 组夜间对白。
同一档案重开后，暂停休息计时并触发一次交谈。
[回放收据](evidence/2026-11-25/break-click/verification.json)记录各进程的时区、原组、行号和音频标识。
批次 2588 的午间休息回放逐组核对了 5 个时段专用回应。

[主线批次 2591](evidence/2026-11-25/break-click/main-verification.json)从工作房间装配休息音源，通过实际 Player 复验工作转休息、暂停交谈和资源释放。源线六次回放按进程核对原声组、行号与音频标识。

## 晨间与傍晚的休息动作

五条对白使用四个原动作，七个角色部件共用动作编号。
呼吸、完成任务和深呼吸的发声点分别为 0.07772021 秒、0.9190755 秒和起始帧。
晨间打哈欠使用两个动画片段。起始片段播完后按原控制器过渡 0.05 秒，再播放结束片段。
批次 2590 在原 Avatar 上以每秒 60 帧采样完整过渡，提示点落在第 23 帧，动作结束于第 320 帧。
[动作收据](evidence/2026-11-25/break-motion/source-motion.json)记录原行号、音频标识、姿态编号和采样摘要。

制作时用 `tools.npr_room.timer_voice --break-cues` 提取四个动作与五条源命令。
在普通休息对白房间上使用 `tools.npr_room.timer_voice_motion` 追加动作 66 和 72，
再用 `tools.npr_room.build_work_voice_room --phase break-cues` 装配两个时段。
角色表情、视线和口形按原行另外核对。

批次 2602 的两个 Player 分别从常规入口启动番茄钟并进入休息。
晨间 10 组、傍晚 5 组均按原音频标识播放，五条动作对白均观察到七部件播放指定片段。
[回放收据](evidence/2026-11-25/break-motion/verification.json)区分源提示时刻和首次查询到播放时的片段时间。

[主线回放](evidence/2026-11-25/break-motion/main-verification.json)核对同一封存动作输入的 15 组原声、五条动作提示和两个 Player 的退出释放。

## 避暑闲谈

完成 `main_01` 并结束计时后，点击交谈按钮可抽中 `smalltalk_01`。
七组闲谈的候选表来自原剧情清单，依据前置剧情、出现时段和内容条件筛选。
同一次抽取中，未读组优先。避暑闲谈首次入选概率为 25%，已读为 5%。
一次闲谈开始后间隔十分钟，同一进程下次选取时排除刚播完的一组。
生日交谈优先，并计入间隔。

本段按第 1201 至 1206 行顺序播放六句原声及当前语言字幕。
第一句使用茶歇状态 `BreakBase004`，其后按源行切换待机、懊恼与点头。
六句播完时保存已读组和本地成就 `SMALL_TALK_HEATSTROKE`。
中途关闭后可再次从首句开始。懊恼和点头已核对起始片段，后续转场、表情、口型、视线和茶具另行验收。

`tools.npr_room.smalltalk_room prepare` 从原控制器定位茶歇动作，准备原 Avatar 和独立采样工程。
令 `AZURE_NPR_MOTION_BATCH=smalltalk`，用 Unity 的 `TimerHumanoidSampler.Run` 导出骨架采样。
`tools.npr_room.smalltalk_room stage` 将动作与六句原声装入生日剧情和工后成就均已接通的私有房间。

[批次 2646](evidence/2026-11-25/smalltalk-heatstroke/verification.json)的四个 Player 使用固定 4% 抽样，
核对前置章节、首句退出、完整六句、成就、间隔内普通回应及已读后重开。
七个部件共比对 155,012 个局部变换，最大旋转误差为 0.0000057°。
同批另有三个 Player 通过[生日交谈回归](evidence/2026-11-25/smalltalk-heatstroke/shared-dialogue.json)。

主线批次 2653 从工后成就房间重建控制器，六句避暑闲谈、生日交谈与旧档成就恢复合计通过九个 Player 的回放。源音频、茶歇姿态索引和两项成就与房间线收据一致。[主线收据](evidence/2026-11-25/smalltalk-heatstroke/main-verification.json)记录三个场景。

## 看向企鹅的闲谈

完成 `main_10` 且计时空闲时，点击交谈按钮可进入 `smalltalk_05`。抽取时，未读的入选阈值为 50%，已读为 5%。
第 1227 行播放首句，第 1228 行切换动作并等待 3 秒，第 1229 至 1233 行接续五句原声。
第 1230 行进入看向企鹅的动作，经过起始片段后循环。第 1232 行切回待机时先播放收尾片段。
读完后记录本组。再次启动房间时，已读组仍按原条件参与抽取。

`tools.npr_room.smalltalk_penguin prepare` 按原控制器选择三个片段。使用原 Avatar 和 `AZURE_NPR_MOTION_BATCH=penguin` 以 60 Hz 采样，再用 `stage` 将对白、音源和动作装入私有房间。
七个角色部件共比对 80,938 个局部变换，最大旋转误差小于 0.000006°。表情、眼球视线、口型及企鹅道具画面另行核验。

[批次 2665](evidence/2026-11-25/smalltalk-penguin/verification.json)使用已读至第九章与第十章的测试档，固定抽样为 4%。四个 Player 分别验证锁定、首句退出、完整播放及已读重开。前两句起点相隔 6.568 秒，其中首句原声长 3.567 秒。七个部件依次播放待机、起始、循环、收尾、待机。批次 2663 同时复验第一组的六句对白和一次性成就。

主线批次 2673 在同一房间分别使用四次 Player 启动，复验企鹅闲谈与避暑闲谈。企鹅闲谈首句时长 3.567 秒，两句起点相隔 6.576 秒。七个部件经过待机、起始、循环、收尾，再回到待机。第十章门槛、中断、读完重开和避暑闲谈的一次性成就均通过。两组共八次退出后，缓冲区和图像余量均为零。[主树回放收据](evidence/2026-11-25/smalltalk-penguin/main-room-replay.json)

## 普通回应的表情与口型

计时空闲时点击交谈可听到 23 组普通回应。抽中一行后，角色按该行的 `FacialMotion` 切换表情。原版使用 0、1、2、4、7 五个值，−1 表示沿用当前表情。声音开始后，嘴部按 `anim_face_talk` 播放。失去音源时按原时长显示字幕。声音停止时收口，字幕停留结束后释放表情。

`tools.npr_room.idle_face_room` 从原控制器读取表情与说话层，按骨架指纹绑定房间面部模型的 57 个变形目标。此入口覆盖常规待机。睡眠和听歌时闭眼的切换由角色休息状态另行核验。

[批次 2678](evidence/2026-11-25/idle-face/verification.json)在同一进程从普通交谈入口点击 24 次。首轮 23 组逐一匹配原声、源行及表情常量，每句在约 0.4 秒和 0.7 秒读取的嘴部权重均有变化。字幕收起后，23 组的表情覆盖均释放。第 24 次点击与上一句不同。

主线普通交谈连续点击 24 次。首轮 23 组与换轮首句均核对原行、原声和两次播放中的口型权重，并在停声后读取闭口权重及字幕结束后的表情释放。复用批次 2673 的两份已读存档，以固定 4% 抽样重开企鹅、避暑闲谈，两组各播放六句，存档文件摘要保持一致。[主树普通回应与旧档回放](evidence/2026-11-25/idle-face/main-replay.json)

## 休息独白

房间空闲和番茄钟休息时，独白先检查整点时段，再检查本次运行的累计工时，最后从通用和所在时段的台词中抽取。每次休息最多播放四句，首次至少等待 60 秒，抽取间隔为 30 至 160 秒。角色说话、剧情和手动交谈占用对白时，独白等待当前对白结束。开启独白过滤后，手动交谈仍可使用。

组装入口 `tools.npr_room.selftalk_room` 按原版标识装入 61 组原声及七语字幕。常规时段有 52 组，整点有五组，工时有四组。整点范围为 7、12、17 时的前半小时及午夜一小时。工时范围为 2 至 3、5 至 6、10 至 15 小时，均含起点。整点与工时按本地日期限次。

普通 Player 在就绪后 59.08 秒自行播放源行 1784。开启过滤后冷重开，连续等待 165 秒保持安静，点击角色仍能听到普通回应。关闭过滤可恢复设置，较新存档保持原字节。详见[批次 2691](evidence/2026-11-25/self-talk/natural.json)。

三个定向 Player 使用受控日期、已完成工时与抽样输入，依次核对五句整点台词及四句工时台词的源行和实际音源。七个角色部件的三个新增动作按原 Avatar 采样，共比对 123,266 个局部变换。详见[批次 2692](evidence/2026-11-25/self-talk/calendar.json)和[动作比对](evidence/2026-11-25/self-talk/poses.json)。

[批次 2698](evidence/2026-11-25/self-talk/motions.json)通过受控抽样触发全部九条按动作出声的独白。四个 Player 核对原声和七个角色部件同步，合掌依次进入起始、维持和收尾片段。三个回放批次合计覆盖 19 个不同剧情组，其余 42 组见下方逐组回放。

[批次 2732](evidence/2026-11-25/self-talk/remaining.json)使用十二个普通 Player，以受控时间和抽样输入补验 42 组常规独白。每组按实际打开的音频、原剧情行和摘要核对。结合批次 2691、2692 和 2698，61 组均有实际播放记录。

主线安装版 Player 在包含两处窗景与蝉鸣的房间使用同一组剧情行复验 42 组独白。十二次退出均释放全部图像及缓冲。[主线逐组收据](evidence/2026-11-25/self-talk/main-remaining.json)

主线批次 2713、2714 在已接入普通回应的房间验证自然独白、过滤开关、整点与工时条件及动作出声，共观察 19 组不同剧情。整点、工时与动作分支使用受控输入。[主树回放及每组源行](evidence/2026-11-25/self-talk/main-replay.json)

批次 2719 使用原装配的生产脚本、实时时钟和随机抽样，房间就绪后 79.188 秒自然播放 `selftalk_break_004`。语音摘要对应通用独白原行，正常退出后资源归零。[原脚本自然触发](evidence/2026-11-25/self-talk/main-natural.json)

## 第四组日常闲谈

原组 `smalltalk_04` 在主线第十三章已读后进入房间交谈抽选。未读时使用 10% 阈值，已读时为 8%，与其他闲谈共用冷却。源行 1221 至 1226 各有一句原声。角色在后两句使用合掌和点头。完整播放后写入剧情记录与本地成就 `SMALL_TALK_CHICADA`，环境菜单随剧情记录开放蝉鸣 `Chicada`。

[批次 2727](evidence/2026-11-25/smalltalk-cicada/verification.json)预置主线第十二章与第十三章的已读档，并将抽样固定为 7%。四个普通 Player 分别覆盖前置未达成、首句退出、六句完整播放和已读重开。七个角色部件同步播放合掌的起始、维持、收尾及点头。提前退出保留原剧情记录。完成后只登记一次成就，开启蝉鸣后重开可听到同一原声。

主线批次 `2743` 使用已读第三十章的留存档案副本，按固定抽样从普通点击进入闲谈。六句原声顺序与原行一致。菜单开启蝉鸣后，使用生产房间冷重开，恢复了同一环境声。第十二章对照档保留普通回应，首句退出的对照档保留原已读记录。[主线回放收据](evidence/2026-11-25/smalltalk-cicada/main-cicada.json)

## 蝉鸣闲谈的双入口回放

编辑器播放预览与 Player 使用相同的四个旧档数据槽和抽样输入进入房间。两端核对六句原声、七个部件同步及完成后开启蝉鸣，Player 使用生产房间冷重开恢复了已读、成就与环境声。[双入口回放及发布来源](evidence/2026-11-25/smalltalk-cicada/main-editor-player.json) · [受影响检查与原始日志](evidence/2026-11-25/smalltalk-cicada/main-editor-player.zip)

## 第七组闲谈

`smalltalk_03` 已读后，第七组 `smalltalk_07` 进入休息交谈的抽选范围。未读阈值为 25%，已读阈值为 5%。与其他闲谈共用十分钟冷却，同一次游玩中排除刚播完的组。

源行 1254 至 1259 各有一句原声，首句延迟两秒。第四句使用已装配的原版合掌动作。六句播完后写入 `room-unlocks`。原版为第七组保留剧情已读记录，成就表列出的闲谈成就是第一至第四组。

批次 2767 使用 4% 抽样与预置的第三组已读档。四次 Player 启动核对锁定、首句退出、六句顺序和重开再抽。七个角色部件依次播放待机、合掌起始、维持、收尾和待机，提前退出保留原剧情记录。[逐句回放收据](evidence/2026-11-25/smalltalk-seven/verification.json)

主线使用登记的安装版 Player 完成四次回放，并核对全部退出日志。[主线回放收据](evidence/2026-11-25/smalltalk-seven/main-seven.json)

## 企鹅闲谈的角色动画

正常房间在第五组闲谈中使用动画线 `5418170` 交付的面部模型和剧情控制器。运行时在身体动作上叠加视线、表情及说话时的口型。房间装配器核对七个角色部件与交付收据，接入当前房间时保留书本布置和工后选项续读。

[批次 2819](evidence/2026-11-26/penguin-room-layers/verification.json)从交谈按钮进入，使用定向抽选输入核对第十章前置、首句退出、六句顺序、完成记录及已读重开。六条原声分别采到七根身体骨骼和面部权重，四次采到三个视线旋转偏移。七部件同步经过片段 37、38、39，最终回到待机。动画线的源控制器对照见其交付记录 `docs/plans/editor-story-choice-2026-11-25/penguin/verification.json`。

```powershell
python -B -m tools.npr_room.penguin_delivery --room $gameRoom --baseline $animationBaseline --issued $animationRoom --proof $animationProof --output $layeredRoom
python -B tools/npr_room/room_runtime.py replay test_smalltalk_player --penguin --room $layeredRoom --output $replay
```

房间装配器在联合项目中保留对白、书本和工后续读，七个模型、关卡和控制器的摘要与已验收房间一致。主线 Player 复验第十章前置、退出、完成和重开，并在六句原声中采集骨骼及面部权重。[主线装配与实景收据](evidence/2026-11-26/penguin-room-layers/main-room.json)
