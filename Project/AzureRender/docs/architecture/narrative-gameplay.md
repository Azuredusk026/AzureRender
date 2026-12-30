# 叙事与玩法桥接

`GameplayBridge` 组合一个叙事实例、命令路由和两条有界消息队列。
每个实例有独立的[黑板](narrative-playback.md)与[信号总线](gameplay-signals.md)。
回调运行在游戏线程。场景和渲染器由宿主管理。

## 路由

`GameplayBindings` 读取版本 1 声明。
`modules` 描述模块标识、调用节点、处理器、收发主题和挂起状态。
`signals` 声明字段类型，可选择叙事入口或项目指令处理器。
节点标识来自当前场景的调用者，每个处理器名有唯一归属。

每个模块的 `reads` 和 `writes` 分别声明可读和可写的黑板字段。
省略列表表示该方向没有授权。整表读取只返回已声明的字段。
完成回执、延迟回复和主动写入使用相同的写权限和类型检查。

| 指令类型 | 执行方式 | 返回约束 |
| --- | --- | --- |
| `invoke` 原生处理器 | 同步调用已注册的计算函数 | 返回出口、结果和黑板补丁 |
| `invoke` 脚本模块 | 入队后继续，脚本从自己的队列取出 | 单出口，无返回字段 |
| `invoke` 信号处理器 | 向已订阅模块广播类型化字段 | 单出口，无返回字段 |
| `await` 脚本模块 | 停在当前节点，保留时钟与参数 | 校验票据、出口、结果与黑板写入 |

指令声明指定输入、输出和参数，详见[指令契约](narrative-commands.md)。
一次推进最多处理 64 个即时调用。输入前后的调用共用额度。
余下调用在下一次更新处理。
消息队列按顺序消费，避免在脚本栈上递归进入另一个模块。
已声明但未使用的指令允许在项目目录中保留。

## 中断与读档

模块可在执行期间发布信号。
绑定台词入口的信号在下一次更新压入片段，最多每次一条。
触发片段的输入不会同时跳过首句。
栈满时消息继续等待。

处理器可在中断期间提交原调用的结果。
执行器保留已验证的回复，等原调用返回栈顶再应用。
如果中断期间的写入使目标台词的入场运算越界，执行器保留交互进度并重新签发票据。
模块在下一次轮询收到 `retry` 为 `true` 的请求，可重新读取黑板并选择有效出口。
失败回复中的字段和写入均不生效。存档同时保存重试标记与进度。
同一挂起帧只能持有重试标记或待应用回复中的一项。
`progress` 按模块声明保存未完成的交互状态。
完成一次调用后，旧票据失效。
没有结果字段的通知保留最近一次结构化结果。

快照保存执行器、两条队列、挂起状态和延迟回复。
恢复核对当前项目的声明与全部记录，重新签发调用票据。
栈内的中断帧必须携带来源、主题与字段。延迟回执只属于后台帧。
脚本只需根据 `poll` 的结果重建当前交互。
`AzureNarrative.Gameplay` 覆盖跨帧回调、分支、信号与异常回滚。

## Lua 回调

玩法节点在库集引入 `engine:/assets_public/narrative/gameplay.lua`。
[最小库集](../../examples/narrative/assets/module.azlualibs)只引用这一份库。
在脚本中将 `NarrativeModule.bind` 返回的函数赋给 `update`。
声明中的 `director` 使用场景内导演节点名。

| 回调 | 键 | 输入 | 返回 |
|---|---|---|---|
| `invoke` | 处理器名 | 当前帧、调用记录 | 可选的黑板修改 |
| `signals` | 主题名 | 当前帧、消息记录 | 可选的黑板修改 |
| `await` | 处理器名 | 当前帧、待办记录 | 未完成时留空，完成时返回 `output`、`fields`、`writes` |
| `update` | 每帧一次 | 当前帧 | 更新常驻控件 |

每帧先消费即时调用，再消费信号。两类每次各取至多八条。
只有当前模块在前台挂起时才调用 `await`。最后调用 `update`。
`frame.values` 只包含声明的可读字段。
`frame.active` 表明当前是否仍需显示交互界面。
`frame.write(changes)` 校验并立即写入，更新当前帧可读字段的值。
`frame.publish(topic, fields)` 发送已获授权的消息。
每次更新结束后，帧内方法失效。

挂起过程中调用 `frame.progress(state)` 持久化完整进度。
恢复时从 `work.state` 重建控件。请将跨帧状态放在进度或黑板中。
[商店交易](../../examples/narrative/assets/merchant.lua)演示注册处理器、恢复选择和返回结果。
自定义更新循环也可以直接使用[服务接口](narrative-runtime.md)。

## C# 回调

将 [GameplayModule.cs](../../managed/Narrative/GameplayModule.cs) 与
[GameplayFrame.cs](../../managed/Narrative/GameplayFrame.cs) 编入项目脚本程序集。
项目引用当前引擎的 `Azure.Engine.dll`。可按项目选用这两个源文件。
接口使用 `System.Text.Json.Nodes`，由原生服务按项目声明检查类型与权限。

在模块构造时分别用 `OnInvoke`、`OnSignal`、`OnAwait` 注册处理器。
脚本的 `Update` 将当前导演对象、帧时长与可选的界面刷新回调传给模块。
[商店实例](../../examples/narrative/managed/Merchant.cs)演示如何选择订阅和处理返回值。

| 调用 | 作用 |
|---|---|
| `frame.Read<T>(name)` | 从已授权的字段快照取值 |
| `frame.Write(changes)` | 发布即时修改，清除当前帧的读缓存 |
| `frame.Publish(topic, fields)` | 发送带载荷的信号 |
| `frame.Progress(state)` | 更新前台交互的完整进度 |
| `new GameplayReply(output, fields, writes)` | 一次提交出口、结果和需随结果生效的写入 |

等待回调返回 `null` 表示本帧继续等待。
即时调用和订阅消息各有八条的单帧处理上限。
回调结束后帧对象失效。每次恢复都从服务读取进度与当前请求。
Lua 和 C# 使用相同的存档格式，票据只在当前执行器和当前请求上有效。

## 跨运行时复验

[玩法回放](../../tests/python/test_narrative_gameplay.py)在独立的工程副本中编译项目脚本。
使用同一份 Player、引擎绑定和 .NET SDK。编译器通过 `PathMap` 记录统一的项目目录和模块目录。
分别从 Lua 和 C# 开始，恢复进度时切换到另一种运行时。
用 `--compare` 指向第一轮的 `gameplay.json`，核对两份项目程序集与引擎绑定的 SHA-256、
共享数据表、存档检查点和帧。运行中的台词按帧计时，挂起帧的时钟必须保持零。
