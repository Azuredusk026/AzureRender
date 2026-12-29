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
