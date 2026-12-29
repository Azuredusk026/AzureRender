# 叙事运行系统

`AzureNarrativeRuntime` 依赖 `AzureNarrativeStages`。
编辑器和 Player 在各自应用入口调用 `registerRuntime`。
项目选择运行系统，编辑器插件由另一份清单控制。
两者的公用宿主只认识通用的系统接口。

## 场景挂载

在 `runtime.systems` 添加 `id` 为 `narrative` 的项。
`config.nodes` 是导演节点标识符列表。
场景可以只包含其中一部分节点。
每个导演拥有独立的执行器、舞台和界面。

系统在游戏线程上响应场景变化。
绑定时按导演节点挂载[场景服务](scene-services.md)。
发生注册冲突时撤回本轮所有注册。
关闭时保留其他系统提供的服务。

## 调用与显示

导演在脚本更新中调用自身的 `narrative` 通道。
`story`、`narrativeCommands` 和 `narrativeStage` 分别声明图、指令和舞台。
服务读取宿主已接受的数据表，也接受调用者提供的 `tables` 记录。
调用返回节点、播放时间、等待状态、结束标志和栈深。

| 操作 | 参数 | 作用 |
|---|---|---|
| `open` | 可选 `start` 和 `tables` | 编译候选图并绑定舞台、皮肤 |
| `step` | `seconds`、`next`、`select` 或 `choice` | 推进局部时间，提交台词或选项输入 |
| `save` | `slot` | 写入当前项目存档 |
| `load` | `slot` | 恢复同一图与修订的存档 |

在注册系统前可用 `PresentationBindings` 添加舞台或皮肤工厂。
一个工厂只处理一个已注册的名字。
`PresentationFrame` 只在调用期间提供运行世界、界面和动画传输。
工厂可持有提供者，界面对象按需获取。

[最小工程](../../examples/narrative/README.md)提供矩形和方块场景。
[执行器](narrative-playback.md)与[舞台](narrative-stages.md)各自定义状态范围。
`AzureNarrative.Runtime` 使用独立工厂检查注册、关闭与导演隔离。

## 存档范围

同一项目内，导演节点名、剧情图 `id` 和逻辑档名共同标识一份存档。
逻辑档名使用小写字母、数字、连字符或下划线，长度为 1 到 54。
两个导演可分别使用 `manual`。同一导演可在不同图上使用同名档。
读取时核对完整标识和图修订。写入时再次比对观测到的记录，冲突保留原档。
存档外层、玩法快照与叙事快照各自带版本。
写入和读取共用格式检查。遇到未知版本或归属不符的旧记录时保留原始字节。

舞台和脚本运行时可以替换。
需要跨舞台读档时，两个场景使用相同导演名、剧情图和兼容的玩法声明。
读取旧项目级档时仅接受图标识相同的存档。
再次保存会写入独立位置，并保留旧文件。

## 玩法接口

绑定 `narrativeGameplay` 表后，模块通过导演上的服务参与同一场景。
[玩法声明](narrative-gameplay.md)定义模块、信号、黑板权限与票据规则。
导演可在请求中设置 `inspect`，返回黑板、最近结果和信号载荷。
外部模块使用本节点身份，以导演对象为接收者。

| 通道 | 操作 | 输入与结果 |
|---|---|---|
| `gameplay` | `poll` | 返回 `ready` 和 `active`。活动时带票据、输入端口、参数和挂起状态 |
| `gameplay` | `take` | 取走本模块的一次即时调用，检查 `active` |
| `gameplay` | `progress` | 以 `ticket` 和完整的 `state` 更新待办 |
| `gameplay` | `complete` | 提交 `ticket`、`output`、`fields` 和 `writes` |
| `blackboard` | `read` | 给出 `key` 时返回 `value`，省略时返回可读的 `values` |
| `blackboard` | `write` | 以 `values` 发送一组原子修改 |
| `signals` | `publish` | 发送 `topic` 和 `fields` |
| `signals` | `next` | 取走一条订阅消息，返回 `active`、主题、来源与字段 |

初始化阶段先检查 `poll` 的 `ready`。
`complete` 校验成功后切换分支并提交当前画面。
触发叙事的信号按游戏更新边界消费。
存档包含黑板、调用、待办、队列和中断栈。

原生模块通过 `registerRuntime` 第三个参数注册即时处理函数。
编辑器宿主和 Player 宿主可选择各自的工厂与处理器。
原生函数按参数计算回执，持久状态由执行器提交。
