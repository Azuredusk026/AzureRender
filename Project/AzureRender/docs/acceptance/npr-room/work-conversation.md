# 工后对话与选项

> 状态为 P3 局部验收。工后短对话的触发、原声音频、组内选项与读档续接通过独立 Windows Player 回放。

20 段 `ShortConversation` 含 80 条带原语音的文本、60 个选项及 60 条结束命令。每个选项按 `ScenarioReader` 的组内查找规则定位回应及下一条结束命令。来源报告登记源表行、七种语言文本、原音频身份和时序。

工作阶段转入休息、正计时暂停或工作结算后，对话可用二十分钟。回到工作阶段会收起尚未使用的机会。触发概率按工作时长线性增加，五分钟达到 25%。成功触发后使用该次机会。停留时间取自源文本命令。

本地档以剧情组、当前阶段和选项编号记录进度。进程重开可继续选择，或从当前语音开头继续。完成原分支的结束命令后清除活动记录。

## 回放

共享队列任务 1719 使用固定随机种子的本机回放工程。第一个 Player 完成真实计时输入，触发 `pomodoroend_11`，在三个选项出现时退出。两个独立 Player 从同一进度的隔离副本分别选择第 2 和第 3 项，按来源身份播放各自的语音，抵达原表第 1480 和 1482 行后清除进度。

可控播放时钟覆盖全部 60 个分支、触发概率和结束写入。任务 1721 使用常规随机配置的项目完成 850 帧房间回归，包含两次音乐启动、五次计时提示音及七个角色部件的同步动作。

| 证据 | SHA-256 |
| --- | --- |
| 常规配置来源报告 | `7f5b443ec1db620d1a7689afe793988f08e488ef738f97779c535019f45c2d2d` |
| 独立 Player 回放 | `cc0cdce456075be533414cfc4923cdc7dce351c16ac32250250b1a0a013c6eb6` |
| 房间回归 | `463b07a5875e6d58d58ca0043489a0d92a2126e151636fffc664454420bae55c` |
| 对话选项画面 | `9cc83e83b47e679f4ce10f8bf182c3849b756f8b70b00f7b1df8cc979b1e4ed3` |

本机工程位于 `assets_private/npr-room-dev/room-choice`。回放工程为同级的 `room-choice-replay`，画面位于 `reference-preview/work-conversation.png`。

## 复验

```powershell
python -B -m tools.npr_room.build_choice_room --room $voiceRoom --output $choiceRoom --source $unitySource --inventory $storyInventory --audio-catalog $audioCatalog --audio-probe $nativeAudioReport
python -B -m tools.npr_room.build_choice_room --room $voiceRoom --output $choiceFixture --source $unitySource --inventory $storyInventory --audio-catalog $audioCatalog --audio-probe $nativeAudioReport --seed 5144
python -B tools/npr_room/test_choice_room_player.py --player $player --project $fixtureProject --resource-root $resources --output $choiceReplay
python -B tools/npr_room/test_room_startup_player.py --player $player --project $choiceProject --resource-root $resources --output $roomReplay --expect-heroine --expect-music
```

## 休息期间的工后选项

番茄钟结束一个工作阶段后，交谈可以抽中工后选项。
正计时暂停时进入休息交谈，恢复计时时回到工作交谈。
同一轮的工作秒数跨休息保留，最终结算后清零。
选项出现后的进度由剧情档案保存，进程重开可继续选择。

常规项目使用原时长与概率。定向回放向对话控制器传入固定抽取结果，
使两个入口分别命中 `pomodoroend_20` 和 `pomodoroend_19`。
计时、点击、选项、播放和保存均经过常规 Player 入口。
封存项目使用 `tools.npr_room.work_choice_phase_room` 同步计时与工后对话模块。
批次 2610 通过八个独立进程。两个进程从计时界面调出选项，六个进程分别从选项存档进入回答。
[回放收据](evidence/2026-11-25/break-choices/verification.json)记录六处原声、原结束行及两个工程的抽取配置摘要。

[主线批次 2616](evidence/2026-11-25/break-choices/main-verification.json)从晨晚动作房间重新装配控制器。两个计时模式的原问题、六条应答原声及结束行与批次 2610 的记录一致，八个进程均完成资源释放。

## 工后交谈成就

工后选项的回答播放完毕后，本地成就档案登记 `TALK_AFTER_WORK_COUNT`。
提示出现、选中回答和播放中途退出均保留原进度。
成就暂时无法写入时，结束检查点的第五项保存待重试标记，下一次进入房间后继续写入。
原四项检查点仍可直接读回。重复回答保留一条成就记录。

[批次 2633](evidence/2026-11-25/work-talk-achievement/verification.json)的五个独立 Player
从真实番茄钟休息入口进入 `pomodoroend_01`。定向回放固定本次抽取组，
核对三个回答的原声与原结束行、高版本成就档案保护，以及重开后恢复写入。

主线批次 2638 从含生日剧情的房间装配控制器，固定抽取首组工后交谈。五个 Player 核对三个原声回答、成就只登记一次、高版本档案保护以及重开静默补写。三个原结束行、生产控制器与剧情矩阵摘要均与房间线一致。详见[主线回放收据](evidence/2026-11-25/work-talk-achievement/main-verification.json)。

已有教程或计时完成记录的旧档在房间加载后的首个可写更新帧补登记成就。
[批次 2649](evidence/2026-11-25/smalltalk-heatstroke/achievement-restore.json)验证高版本成就档案保护、
恢复兼容格式后补写两项成就，以及再次重开后的原字节。

实际主树批次 2658 使用本地 Release Player 完成五次启动。高版本成就档在 90 帧内保持原字节，恢复可写数据后补登教程和计时两项。另一份使用版本一日历的档案在首次加载后补登，两次冷重开的成就文件摘要和修改时间均一致。批次 2657 的轮询曾遇到 Windows 文件访问冲突，完整复跑结果见[主树旧档案收据](evidence/2026-11-25/smalltalk-heatstroke/actual-main-reopen.json)。

## 第二组工后对话

玩家从番茄钟休息阶段点击交谈，可以进入 `pomodoroend_02`。选择回答会登记当前剧情组、回答阶段和选项编号。若选项暂时无法保存，正常退出时会再次尝试写入最近一次选择。存档版本高于控制器支持的版本时，保留其内容。

[批次 2807 的五次 Player 回放](evidence/2026-11-25/second-work-choice/verification.json)固定本次抽选组。一次进房触发提问，三个回答分别核对原声及结束行。第三个回答先在较新档案下被拒绝写入，恢复可写档案后立即正常退出。冷重开从第三个回答开头播放，播放结束后清除活动记录。

## 主线联合房间

共用 Release Player 在联合房间验证番茄钟结束后的第二组交谈、三项选择、响应中退出及重开恢复。[主线实景收据](evidence/2026-11-25/second-work-choice/main-room.json)登记存档检查点和三个分支的原声。
