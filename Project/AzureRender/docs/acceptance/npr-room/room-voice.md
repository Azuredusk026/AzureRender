# 角色空闲语音

> 状态为 P3 局部验收。空闲单句回应的原声音频、简体中文字幕和结束时序通过独立 Windows Player 回放。

原版 `ReactionTalkSelector` 使用 23 个普通空闲回应。每条回应以源剧情组和 `LocalizationMaster` 身份定位语音，在来源报告登记语言文本、原音频 GUID、采样长度和表情参数。编排工具可选七种源语言，房间验收使用简体中文。

计时处于空闲时可从房间的对话按钮触发回应。选择池每轮使用各回应一次，换轮时避开上一条。播放期间的重复输入保持当前回应。字幕与原语音同时开始，播完后按原参数停留一秒。

角色点选、休息时段的回应、嘴形与表情同步按各自功能验收。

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

晨间和傍晚共 15 组，包含五处计时语音命令。
这些命令依赖动作的发声提示点及结束时序。
此版本在这两个时段提供通用池。
封存房间使用 `build_work_voice_room --phase break` 装配休息对白。

批次 2585 通过工作切换到休息，按原声身份核对 20 组通用和 11 组夜间对白。
同一档案重开后，暂停休息计时并触发一次交谈。
[回放收据](evidence/2026-11-25/break-click/verification.json)记录各进程的时区、原组、行号和音频标识。
批次 2588 的午间休息回放逐组核对了 5 个时段专用回应。

[主线批次 2591](evidence/2026-11-25/break-click/main-verification.json)从工作房间装配休息音源，通过实际 Player 复验工作转休息、暂停交谈和资源释放。源线六次回放按进程核对原声组、行号与音频标识。
