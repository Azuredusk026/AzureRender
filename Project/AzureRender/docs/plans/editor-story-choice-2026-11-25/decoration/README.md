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
python -B tests/python/test_editor_decoration_shop.py --editor $editor --player $player --wallet $wallet --output $output
```

## 购买回放

批次 `2635` 验证了三个独立 Player。2,999 点时确认区域显示余额不足，默认杯保持可见，存档中不存在购买记录。3,000 点时可确认购买，余额归零，钱包新增一条 `Cup_2A` 的 3,000 点记录，付费杯立即替换默认杯，购买提示音启动一次。

重开后，付费杯仍处于装备状态。连续选择两次，账本逐字节一致，购买提示音启动数为零，桌面杯子的像素与首次购买后相同。首轮回放发现夹具把整数余额显示为 `2999.0`，商店现按整数显示点数。

[原版字段与文件摘要](source.json) · [交易与外观结果](purchase.json) · [编辑操作、存档和 Player 截图](purchase.zip)

主线批次 2641 使用安装树的编辑器和 Player 复验同一制作场景。三个 Player 分别验证余额差一点、足额购买和已持有重选，购买提示音启动数为 0、1、0。两份实现收据的制作场景与账本摘要一致，钱包脚本转换为 LF 后摘要一致。桌面区域有 11,502 个像素的红色分量随购买改变，重开后与本次购买结果逐像素一致。[主线收据](main-verification.json)与[九张输出图](main-captures.zip)保存本地结果。

## 对话完成后的杯子解锁

`MugCup_2` 的原版条件为完成 `smalltalk_01`。解锁服务查询 `ScenarioProgressData.PlayedScenarioGroupIDs` 中的完整标识。独立项目使用两页自写对话作为入口，将已完成的标识登记在 `room-unlocks` 的剧情组列表中。

作者为既有桌面项目添加第三只杯子，在既有脚本组件中更换脚本引用并摆放杯子，保存后重开。回放使用已持有 `Cup_2A` 且仅读过 `smalltalk_02` 的档，分别验证离开对话、读到结尾以及重开后切换两只杯子。

批次 `2644` 完成三次独立 Player 回放。中途退出后，原进度文件逐字节一致，剧情杯仍锁定。读完第二页后，完成列表新增 `smalltalk_01`，原有的 `smalltalk_02` 和城市授权均保留。选择剧情杯后，场景中只有该杯可见。

重开后恢复剧情杯，切到已购杯再切回，两种杯子的三维画面分别与各自首次显示时一致。再读完整段对话，完成记录仍只有一条 `smalltalk_01`，购买账本逐字节一致，余额为零。
[剧情解锁与存档结果](story.json) · [作者操作、Player 截图与存档](story.zip)

以购买回放生成的小剧场及 `exact-profile` 为输入，在新目录复验剧情装饰。

```powershell
python -B tests/python/test_editor_story_cup.py --editor $editor --player $player --wallet $wallet --project $project --profile $profile --output $storyOutput
```

主线批次 2650 复用了批次 2641 的桌面工程和 3,000 点购买档。三个 Player 分别核对中途离开、完整读完和再次重开。剧情只登记一次，重开后可在两只已持有的杯子间切换，账本字节与购买时一致。详见[主线收据](main-story.json)与[十七张画面](main-story-captures.zip)。
