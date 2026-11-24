# 杯子装饰的购买与装备

## 原版依据

Recovery Windows 1.17.3 的 99 项装饰中有 78 项按点数购买。
`UnlockDecorationMaster` 中的 `Cup_2A` 价格为 3,000 点，皮肤枚举值为 1002001。
`MugCup_1` 为初始可用的同类装饰。独立项目用两件自行制作的三维杯子表示这两个条目。

`UnlockConditionService` 先检查标识是否已购，再按价格检查余额。
`PlayerPointService.ConsumePoint` 成功后，购买服务将标识加入已购列表并保存。
`DecorationButtonUI.Purchase` 在交易成功后播放购买提示音并装备皮肤。
已持有的皮肤经选择入口装备，同一类别中只有所选皮肤处于使用状态。

| 内容 | 原版字段 | 独立项目存档 |
| --- | --- | --- |
| 点数与持有 | `PointPurchaseDataV3.Point`、`PurchasedDecorations` | 房间钱包从 `work-calendar` 读取累计点数，按 `room-purchases` 中的标识和价格计算余额。 |
| 当前杯子 | `DecorationSaveData.DecorationDic[skin].IsActive`，序列化为 `DecorationData._isActiveForSave` | `desk-cup` 保存当前皮肤标识，重开时核对持有权。 |

## 编辑器制作

在小项目中为桌面控制器挂载商店脚本，将付费杯放到默认杯的桌面位置。
保存并重开，分别使用 2,999 点和 3,000 点的独立档打开商店。
购买回放核对可确认状态、余额、账本、可见节点和桌面画面。

在引擎目录执行以下命令。`$wallet` 指向房间线的 `room-wallet.lua`，
`$editor` 和 `$player` 分别指向 Release 编辑器及支持游戏界面点击的 Player。

```powershell
python -B tools/test_editor_decoration_shop.py --editor $editor --player $player --wallet $wallet --output $output
```

## 购买回放

批次 `2635` 验证了三个独立 Player。2,999 点时确认区域显示余额不足，默认杯保持可见，存档中不存在购买记录。3,000 点时可确认购买，余额归零，钱包新增一条 `Cup_2A` 的 3,000 点记录，付费杯立即替换默认杯，购买提示音启动一次。

重开后，付费杯仍处于装备状态。连续选择两次，账本逐字节一致，购买提示音启动数为零，桌面杯子的像素与首次购买后相同。首轮回放发现夹具把整数余额显示为 `2999.0`，商店现按整数显示点数。

[原版字段与文件摘要](source.json) · [交易与外观结果](purchase.json) · [编辑操作、存档和 Player 截图](purchase.zip)

主线批次 2641 使用安装树的编辑器和 Player 复验同一制作场景。三个 Player 分别验证余额差一点、足额购买和已持有重选，购买提示音启动数为 0、1、0。两份实现收据的制作场景与账本摘要一致，钱包脚本转换为 LF 后摘要一致。桌面区域有 11,502 个像素的红色分量随购买改变，重开后与本次购买结果逐像素一致。[主线收据](main-verification.json)与[九张输出图](main-captures.zip)保存本地结果。
