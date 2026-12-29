# 叙事舞台

`AzureNarrativeStages` 依赖 `AzureNarrative` 和 `AzureRuntime`。
舞台通过独立的项目表绑定逻辑名与场景资源。
同一剧情文件可以在不同机位、坐标系与模型间复用。
舞台与对话皮肤分别实现采样和交互展示。

采样在文档线程或游戏线程上执行。
一份映射只用于一次场景绑定。
运行时在替换场景时解除实体关联。
编辑预览使用独立状态，时间拖动不会触发玩法或动画事件。

## 舞台表

`narrativeStage` 采用版本 1 的数据表。
`adapter` 选择舞台，`skin.type` 选择对话界面。
`targets` 将逻辑名映射到图层或场景节点。
`initialShot` 指定 `shots` 中的初始机位。

| 处理器 | 参数 | 作用 |
|---|---|---|
| `stage.camera` | `shot` | 选择逻辑机位 |
| `stage.transform` | `target` 和姿态 | 设置相对初始姿态的偏移与比例 |
| `stage.play` | `target`、`motion` | 以指令时刻为原点叠加动作 |

`motions` 内每个动作按 `keys` 的 `time` 排序。
关键点之间线性采样，首尾保持端点值。
姿态字段为 `x`、`y`、`z`、`yaw` 和 `scale`。
同一时刻的指令按源文件顺序执行。

## 两种绑定

`layered-2d` 用 `pixelsPerUnit` 将横纵偏移换算为像素。
纵轴向上，换算到屏幕时反向。图层采用统一缩放。
机位表记录 `x`、`y` 和 `zoom`。
深度和偏航由三维舞台解释。

`scene-3d` 将机位名绑定到具有相机组件的实体。
采样从绑定时的变换开始，写入平移、偏航和缩放。
动作可指定 `trigger`，由运行时提交给目标节点的动画状态机。
实体代次失效时，本帧拒绝写入。

## 扩展契约

自定义舞台实现 `IStageAdapter` 的校验与采样接口。
界面实现 `IPresentationSkin`，单独处理台词与选项。
编辑预览使用激活标识 0，适配器只投影给定时刻。
`AzureNarrative.Stages` 检查双舞台的时间定位与实体隔离。

## 编辑器接入

编辑器插件通过 `EditorStageBindings` 按名称注册 `IStageView` 工厂。
将注册表传入 `registerPlugin`，诊断与预览使用相同的工厂集合。
每个视图给出验证用的适配器，再按绝对时间返回一帧数据。
三维视图持有独立的场景副本，只安装变换和相机。

`StoryDocument` 持有不可变数据和 `IStoryProjection`。
通用投影编译叙事图，时间轴按指令表投影 `cues`。
分层项目使用 `LayeredProjection` 实现原有轨道读写和采样。
舞台表与指令表任一发生变化，编辑器按同一批数据验证候选版本。

在[最小工程](../../examples/narrative/README.md)选择二维或三维启动场景。
通过 `Story Writing` 定位 `close`，将时间指针移到 0.75 秒。
把动作时间键拖到 0.9 秒，画面应回到动作开始前。
撤销会恢复轨道和当前时刻的采样。
