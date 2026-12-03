# 环境与装饰解锁

> 状态为 P0 静态证据。解锁、购买和窗景运行按 P3 与 P4 验收。

Recovery 的 `UnlockEnvironmentMaster` 与 `UnlockDecorationMaster` 为每项内容定义可用条件。目录保留源条件、参数和移动版试玩标志。Windows 本地使用 `UnlockConditionService` 的规则，剧情条件按已完成的源剧情组 ID 判断，点数条件按购买记录判断。

| 目录 | 项目 | 初始可用 | 剧情解锁 | 点数购买 | 带截止时间 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 环境 | 46 | 12 | 27 | 7 | 2 |
| 装饰 | 99 | 8 | 13 | 78 | 0 |

所有剧情条件均能在源剧情组表中定位。环境截止时间属于 ValentineSweets 与 Brook。购买价格及截止时间保留原值。

两次独立提取得到 SHA-256 `326bb0be2016dbf1a3d8ba7f3e2b81c1de39c2e96a6762ae08da3121dca3afea`。本机报告位于 `assets_private/npr-room-dev/source-lock/unlock-catalog.json`。

## 统一房间杯类购买

房间的 `Cups` 入口提供默认杯和可购买杯。
默认杯使用 `MugCup_1`，`Cup_2A` 标价 3,000 点。
两款杯具均使用项目自有模型。

自 2025 年 12 月 25 日起，进房时发放一次 10,000 点。
首赠、购买权益和当前装备分别保存。
购买成功后尝试装备，保存成功时切换杯具显示。
装备保存失败时保留所有权，下次选择可以继续装备。

正式房间的 RmlUi 测试覆盖取消、购买、装备失败、重试与重开。
独立钱包夹具覆盖 2,999 和 3,000 点的边界及首次发放。
独立 Player 通过杯具入口验证购买、换装和单次扣款。
冷开从同一项目档恢复杯具和海岸窗景。
姿态追踪记录实际绘制的杯具和窗景实体。
[L1 验收收据](evidence/2026-12-03/room-cup-purchase-l1.json) · [Player 冷开验收收据](evidence/2026-12-04/room-cup-window-cold-l2.json)

## 复验

```powershell
python -B -m tools.npr_room.unlock_catalog --source $unitySource --inventory $storyInventory --output $unlockCatalog
python -B -m unittest tools.npr_room.test_unlock_catalog
```
