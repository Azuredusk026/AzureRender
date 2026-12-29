# 在叙事图里接入玩法

本例在编辑器内添加一次首单优惠。
编辑器保持打开，商店沿用已有的交易逻辑。
验证时检查价格、余额、退出分支和中断后的恢复位置。

## 打开工程

1. 将[最小工程](../../examples/narrative/README.md)复制到自己的项目目录。
2. 打开副本中的 `shop.azureproject`，启动场景为 `assets:/shop.azurelevel`。
3. 在编辑器中选择 `Story Writing`。保持 `Auto reload` 开启。

项目清单中 `plugins` 的 `narrative` 挂载编辑工具。
`runtime.systems` 中的同名系统为 `director` 节点提供运行服务。
[场景](../../examples/narrative/assets/shop.azurelevel)中的 `merchant` 是独立玩法节点。
它和导演在同一关卡内运行。

## 添加一种交易指令

打开 `assets/shop-commands.azluadata`，在 `value.commands` 数组末尾加入下列对象。
保存前检查与前一个对象之间的逗号。

```json
{
  "id": "IntroPrice",
  "title": "First offer",
  "category": "Offer",
  "color": "#e5a858",
  "handler": "trade.open",
  "execution": "await",
  "inputs": [{"id":"enter"}, {"id":"retry"}],
  "outputs": [{"id":"paid"}, {"id":"cancel"}],
  "parameters": [
    {"id":"item", "type":"string", "default":"Key", "maxBytes":16},
    {"id":"price", "type":"integer", "default":2, "minimum":1, "maximum":5}
  ],
  "results": [
    {"id":"item", "type":"string", "maxBytes":16},
    {"id":"paid", "type":"integer", "minimum":0, "maximum":5}
  ]
}
```

`id` 标识图卡类型，`handler` 选择运行时处理器。
这类图卡和标准交易共用 `trade.open`，所以保留它约定的输入、出口、参数与结果。
修改后若看到错误，先按诊断修正文件。上一份有效图在此期间仍可查看。

## 插入图卡

1. 在 `Search nodes` 输入 `intro`，点击 `+ Command`。
2. 选择 `Offer` 下的 `First offer`。新卡插入 `intro` 和 `shop` 之间。
3. 在 `Branches` 把 `paid` 连到 `receipt / in`。
   `cancel` 保留为 `shop / enter`。
4. 把 `price` 改为 1，点击 `Apply`。
5. 在 `Edit` 菜单撤销一次，价格应回到 2。重做一次，价格应为 1。
6. 打开剧本检查，确认可达节点为 8，错误数为 0。

要修改台词指向的入口，用台词检查器的 `Next node`。
同一指令的不同入口按端口列出。也可从图卡输出端直接拖到目标输入端。
时间键只接收声明了时间轴支持的即时调用或舞台指令。
`await` 在节点上挂起并等待明确回复。

## 在同一场景验证

点 `Play story`，从首句点 `Next`。应看到价格 1。
若从交易节点直接试玩，将跳过首句的准备指令。

| 操作 | 预期 |
|---|---|
| `Leave` | 回到标准交易，价格 2，余额 5 |
| 重新从首句试玩，点 `Next`、`Select`、`Signal` | 交易被临时收起，显示信号台词 |
| `Next` | 恢复原报价和选择，可直接购买 |
| `Buy` | 余额 4，收据 1，满足持有物品和余额条件，出现 `Use` |
| `Use` | 物品消耗，进入 `used` |

在选择物品后或中断台词时点 `Save`。
下次运行点 `Load`，应回到相同位置。
回复关联的票据由运行时重新签发。玩法依靠已保存的进度恢复控件。

## 换成自己的玩法

先决定是否需要等待结果。通知或计数更新可用 `invoke`。
背包、商店、小游戏等需要交互结果的节点用 `await`。
在 [玩法表](../../examples/narrative/assets/shop-gameplay.azluadata)声明模块所用的节点名、处理器名与黑板权限。
信号需要指定载荷字段、发布方和订阅方。要触发剧情时再指定 `entry`。

Lua 玩法通过[回调库](../architecture/narrative-gameplay.md)注册处理函数。
C# 玩法通过 [GameplayModule](../architecture/narrative-gameplay.md#c-回调) 注册即时调用、等待和信号回调。
参考[交易脚本](../../examples/narrative/assets/merchant.lua)和[对应的 C# 脚本](../../examples/narrative/managed/Merchant.cs)。
声明文件生成编辑控件。实际交易、库存或谜题规则由对应玩法模块实现。

更换表现时参照[舞台与皮肤](../architecture/narrative-stages.md)。
同一剧情图可绑定分层画布或三维场景，处理器与黑板无需依赖摄像机或渲染通道。
