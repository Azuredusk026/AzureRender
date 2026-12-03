# 工时奖励与等级

> 状态为 P3 局部验收。本地普通模式的工时奖励、等级与退出恢复通过独立 Player 回放。

经验和积分按 Recovery `GameParameterMaster` 的参数计算。原参数每分钟提供十点经验与十点积分，单次计算上限为十二小时。经验保留小数，积分截为整数。首级经验至少达到一次升级需要的数值，等级按原表的 37 项阈值和后续默认阈值递进。

普通房间按原版集数读取 `room-unlocks` 的顺序已读列表。
读至第 30 章时，等级上限为 32。
顺序读完第 31 章后，后续结算可继续升级。
工时统计界面显示本地等级和累计积分。[环境声面板](ambient-access.md#环境声购买)按已提交的购买记录显示可用余额。主线进度、合作模式和平台成就按对应场景验收。

版本 2 的 `work-calendar` 槽将工时、等级、经验、积分和活动回合秒数一起原子提交。版本 1 的记录在首次提交时保留日工时。重开将已写入的活动回合结算一次，随后清空待结算秒数。

## 统一房间杯类商店

结束计时后，杯类商店按已保存的工时积分、首赠积分和购买记录计算余额。已打开的商店每 0.25 秒刷新余额。暂停期间不累计工时，重复结束同一回合也不会增加积分。

统一房间经实际界面开始、暂停、继续并结束计时。有效工时 60 秒，旧档的 42 秒日工时保留。杯类商店余额从 7,000 点更新至 7,010 点。独立运行时重开同一存档后，余额仍为 7,010 点，已购杯具和工时存档一致。冷重开由脚本运行时测试覆盖。[窗口 105 验收记录](evidence/2026-12-03/room-work-reward-l1.json)

## 回放

### 正式房间积分与杯具

独立 Player 使用同一档案接续正计时、结算工时并购买杯具。
回放每 30 个模拟帧推进一秒，按存档记录核对有效工时。
杯具面板支持换回默认杯，再装备已购杯具。
冷开核对首赠、工时、购买记录、装备及章节进度。
[原生回放收据](evidence/2026-12-04/room-reward-wallet-l2.json)

```powershell
python -B tools/npr_room/test_room_reward_wallet_player.py --player $player --project $roomProject --resource-root $resources --output $walletReplay --warm-cache $warmCache --seed-profile $seedProfile
```

### 正式房间两轮番茄钟

正式房间用原生按键将专注和休息各设为一分钟，共两轮。
计时通过固定帧步长推进。回放记录专注、暂停、恢复、休息、第二轮专注和结束提示。
账本仅结算两轮专注工时。冷开复核时长、模式、积分与个人档案。
[番茄钟周期收据](evidence/2026-12-04/room-pomodoro-cycle-l2.json)

```powershell
python -B tools/npr_room/test_room_profile_player.py --pomodoro-cycle --player $player --project $roomProject --resource-root $resources --output $timerReplay --warm-cache $warmCache --seed-profile $seedProfile
```

### 工时与退出恢复

共享队列任务 1685 使用四个独立 Player。带有十秒历史工时的测试档在结束番茄钟后升至二级。关闭活动正计时后重开，工时保留，经验结算为约 0.594444。第四个进程打开同一档后，存档字节保持一致。
可控时钟与数据测试覆盖旧档、写入失败重试、正计时恢复、积分计算和 32 级上限。同批次通过 850 帧启动及房间回归。

| 证据 | SHA-256 |
| --- | --- |
| 回放报告 | `442640450ee3c12eaca72c0042d8c891ad4b8eeae6f4c5e38f55e3db608624a4` |
| 房间回归 | `d5dc63ff812adf53a031a210b7496aab60a71931dc671cac6d7a06162aa5f9c0` |
| 工时与等级画面 | `d1854dc020644ea3240fea212765b227b3346dbf9ec76abd85da6abf83b3565b` |

本机工程位于 `assets_private/npr-room-dev/room-work-progression`，画面位于 `reference-preview/work-progression.png`。

## 日历每周起始日

Recovery 的 `AllPlatformSettingData.FirstDayInWeek` 默认采用星期日。`SettingUI` 提供七天选项，`CalenderCoreUI` 按所选星期排列列标题，并按当月一日所在星期填充日期。

房间统计面板以七列显示当月日期。每周起始日写入版本为 1 的 `calendar-first-day` 存档。写入成功后更新列表，写入失败时保留当前排列。重开读取已保存的选项，较新版本的存档保留原字节。工时统计以日期为键。

Lua 测试覆盖七种起始日、闰年二月、跨年月、写入失败及重开。共享队列任务 2097 使用 RTX 4060 上的两个独立 Player，通过原生界面分别选择星期一和星期六，核对两次存档与退出释放结果。诊断关卡通过正式计时脚本和界面运行。

本机 `work-calendar-first-day/calendar-first-day-replay.json` 的 SHA-256 为 `63c0685761850ab4d5e5f5e0f1fd8070f938b0c4cd38df3651f87f3e7dc66eab`，同目录保存回放脚本和退出日志。

## 日历月份与日工时

统计面板打开时显示本地当前月份及当天工时。月份按钮按月翻页，在年份边界遵循 Recovery `CalenderCoreUI` 的 2025 年 1 月至 2998 年 12 月范围。月份使用实际天数，七列布局延续已保存的起始日。

点击日期读取同一 `work-calendar` 槽中该日的工时。翻页保留选中日期，选中当天时计时进度随帧更新。浏览和选择使用会话内状态。Lua 回归覆盖跨年翻页、闰月、空白日期、在途工时、起始日变更和月份边界。

任务 2098 通过原生 Player 界面从当天的 18 秒切换到上月末的 61 秒，再返回当天。两次翻页和日期选择均由界面按钮触发。回放后工时存档字节一致，退出时 GPU 缓冲和图像计数归零。本机 `work-calendar-history/calendar-history-native.json` 的 SHA-256 为 `3d2cf588da6d51cc88988c9080fb49db3f5ea5f4905d979fca2d42c41b15fdd2`。

## 完整房间日历

统计面板位于计时器左侧，待办面板位于计时器下方。星期列、起始日设置和日工时标题使用 Recovery 的本地化条目。切换房间语言时刷新日历文本，保留所选日期和工时。

任务 2101 从启动关卡进入完整房间。两个独立 Player 分别以 1280×720 和 960×540 客户区运行。两次均在日历与待办同时打开时翻页、选择日期并新增待办，逐项核对七种语言的工时标题。关闭日历后切换语言，重开时显示所选语言。工时数据保持一致，两次退出均释放全部 GPU 缓冲和图像。

本机 `work-calendar-full-room/room-calendar-replay.json` 的 SHA-256 为 `cc6191c9e69a0c50fab69624490f1abd614ba16ef0ce03e8462d8976effaac15`。同目录保存运行命令和校验日志。

## 复验

```powershell
python -B -m tools.npr_room.build_work_calendar --room $todoRoom --source $unitySource --output $progressionRoom
python -B tools/npr_room/test_pomodoro_runtime.py --lua $luaDll
python -B tools/npr_room/test_work_calendar_player.py --player $player --project $progressionProject --resource-root $resources --output $replay --expect-progression
python -B tools/npr_room/test_room_calendar_player.py --player $player --project $roomProject --resource-root $resources --inventory $storyInventory --output $calendarReplay
```

## 第 31 章完成后的经验

[批次 2571](evidence/2026-11-25/main31-level/verification.json)使用三次常规 Player 启动。
两份前置档分别按原集数记录前 30 章和前 31 章。
第一个档在等级 32 结算约 1.63 秒，新增经验为零。
第二个档从 749.9 经验开始，结算约 1.62 秒后升至 33 级。
重开后，等级、剩余经验及已读列表与结算结果一致。
日历月份和剧情列表均可翻页，三个进程正常关闭。

[主线复测](evidence/2026-11-25/main31-level/main-verification.json)覆盖第 31 章已读前后的正计时结算、重开及日历翻月。三次退出均完成 Lua 检查与图形资源释放。
