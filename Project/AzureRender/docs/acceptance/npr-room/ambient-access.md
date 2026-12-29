# 环境声解锁

> 状态为 P3 局部验收。Windows 环境声按剧情和购买记录验证可用范围。

28 种循环环境声使用[原版环境解锁表](unlock-catalog.md)中的条件。锁定项显示条件并屏蔽音量操作。已过截止时间且未解锁的项从面板隐藏。已有的音量记录保留在本地档，播放时按当前解锁状态核对。

`room-unlocks` 槽保存版本、已完成剧情组及已有授权的源环境名。环境声购买写入 `room-purchases`。剧情完成、窗景联动和首次解锁通知按各自功能验收。

## 环境声购买

环境声面板显示可用积分，点击可购买的锁定项目打开确认区。城市和水母定价 14,000 点，地平线定价 6,000 点。余额不足时隐藏确认按钮。取消后保留当前余额和音量。

购买记录保存环境原名和原价。已提交的购买金额从累计积分中扣除。
一次写入同时记录权益和扣点。提交成功后播放原 `BuyItem` 音效并启用对应环境声。

购买记录重开后继续有效。[城市窗景回放](city-window.md#窗景开关与恢复)登记画面联动。
购买专属剧情及装饰按对应场景验收。

任务 1859 从常规启动路线运行三个独立 Player。13,999 点的独立档无法确认城市购买。
15,000 点的档覆盖取消与较新版本文件的写入拒绝。

恢复可写档后成功购买城市，余额为 1,000 点。
重开时恢复城市声音，原购买按钮保持不可用，地平线仍受余额限制。
三次退出后 GPU 资源计数均为零。

本机报告位于 `room-opening-purchases/validation/purchases/`。来源清单 SHA-256 为 `bac89e19193c97d8e40463e555f596fcb917becde62ed73a9c0ec0948d0daf72`。回放报告 SHA-256 为 `89ccbb15c0446d605383f9750bf8db6fcc53388d409048c8893145a05fbba7f9`。

任务 1860 在同一工程通过中文笔记、排序、删除、版本拒绝和重开回放。

## 窗景与环境声共用积分

[独立预览](room-quality-tiers.md#主线入口与回看)使用 `--environment-shop` 装配本地积分和窗景购买。
环境声与窗景共用 `room-purchases`。每项只收一次积分。
切换窗景单独保存到 `room-window-selection`，音量和静音写入 `ambient`。
若购买成功而窗景保存失败，再次选择只重试窗景。
购买水母、城市或极光可开放对应的[附加剧情](room-quality-tiers.md#窗景购买与附加剧情)。
三个入口只读取购买记录。领取积分、赠予道具或选择窗景均不能代替购买。

按源服务的本机日期，从 2025 年 12 月 25 日起可首次领取 10,000 点。
`room-first-points` 在首次正常更新时提交。写入失败后打开菜单可重试。
余额按工时累计和首次领取之和扣除已购金额。
[积分脚本](../../../examples/npr-room/assets/room-wallet.lua)读取工时档版本 2 和含绘本活动的版本 3。

| 窗景 | 每项积分 |
| --- | ---: |
| 极光、城市、水母 | 14,000 |
| 地平线 | 6,000 |
| 摩天轮、郁金香、新绿 | 1,000 |

### 独立预览回放

[回放记录](evidence/2026-12-23/environment.json)按原编号保存输入、画面和存档摘要。
五关卡使用 1280×720、2× MSAA、共享光照和简体中文。
测试档预设等级 37、工时积分 41,000 和剧情前置记录。
购买完成后的存档按摘要复制到独立测试目录，随后在该目录连续重开。

| 批次 | 实测范围 |
| --- | --- |
| 11828 | 取消首笔后逐项购买，七笔共 51,000 点。余额归零，重复选择保留原收据。 |
| 11836 | 28 条循环原声逐一启用至 50%。前 27 条分别静音，55 次存档与预期一致。 |
| 11834、11838 | 正常列表分别完成 29 次窗景选择，逐项验证保存编号。 |
| 11838 | 另一进程恢复地平线与循环声。工时、解锁、首次积分、购买、选景和音量均保留。 |

批次 11823 在脚本初始化期间尝试条件写入，被宿主的初始化事务拒绝。
首次领取移至正常更新后，批次 11828 通过。
批次 11832 的外部读者阻止两次 Windows 文件替换，画面显示保存失败。
普通读句柄复现共享冲突 32，改用[共享读取](../../../tools/save_snapshot.py)后批次 11836 通过。

[脚本复验](../../../archive/npr_room/test_room_environment_shop.lua)还覆盖余额不足、取消、写入失败和过期隐藏。
烟花两条短音效按剧情触发验收。剧情档预置只验证菜单可用性。
各环境的完整解锁过程、声音听感及与原画面的逐项对照继续单列。

## 回放

共享队列任务 1724 使用两个独立 Player。档内有小雨和城市声的音量记录。
无解锁记录时，只有初始可用的大雨能播放。

提供 `main_19` 的完成记录和 City 的购买记录后，重开恢复三个环境声。
单独静音小雨时保留其 45% 音量。

可控日期验证 Brook 在截止时刻仍可显示锁定项，截止后隐藏，已取得的剧情解锁继续有效。任务 1725 通过 850 帧启动、提示音、曲库和角色回归。

| 证据 | SHA-256 |
| --- | --- |
| 接入报告 | `9f7c03b2b3241194823e015737996fa07ce87c7ba160f3382cfe068fcf17913d` |
| 独立 Player 回放 | `a129736ad0dd812a113b6c9914b41251a20759b41f8bf5d3441d5fb447636c87` |
| 房间回归 | `49cdb7c03b6552c8e40c2f9ce5595ebdb55ffbe49e8f69b88930527eb154c88b` |
| 锁定面板 | `04cafbe2a628d14d9ff2351a9f17ab9570fc41efcc9a8ee1447ee375eeddf7f3` |

本机工程位于 `assets_private/npr-room-dev/room-unlocks`。

## 复验

```powershell
python -B -m tools.npr_room.build_unlock_room --room $choiceRoom --output $unlockRoom --source $unitySource --unlock-catalog $unlockCatalog
python -B tools/npr_room/test_unlock_room_player.py --player $player --project $unlockProject --resource-root $resources --output $unlockReplay
python -B -m tools.npr_room.build_purchase_room --room $openingRoom --output $purchaseRoom --source $unitySource --unlock-catalog $unlockCatalog
python -B tools/npr_room/test_purchase_room_player.py --player $player --project $purchaseProject --resource-root $resources --output $purchaseReplay
```

## 原创购买提示音失败隔离

环境购买提交后，可选提示音失败仍继续启用环境。
相机轨迹的可选提示音同样使用可恢复播放。

队列 2394 验证两个原创零价条目和独立相机轨迹。
提示音损坏时，首项购买与环境存档成功。
相机轨迹节点到达位置 `[1,2,3]` 和旋转 `[0,45,0]`。
修复音频后，第二项购买及相机提示音可播放。
两个 Player 重开保持购买记录及独立环境声。
Vulkan 校验和退出释放均通过。
[反馈隔离报告](evidence/2026-11-24/feedback-cue-failure/verification.json)记录来源与状态。
