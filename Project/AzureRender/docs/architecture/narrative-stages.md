# 叙事舞台

`AzureNarrativeDocuments` 提供编辑器与运行时共用的文档、采样与时间键契约。
它只链接 `AzureNarrative`。文档以 JSON 值接收和返回剧本。
项目源文件层负责数据表的编解码、分章和字节预算。
`StoryStage.project` 创建不可变投影。
可选的 `prepareText` 在投影前按剧本准备计时函数，接收文档和每秒字符数。
计时函数返回每句文本的显示时长，单位为秒，必须是有限非负值。
默认按 UTF-8 码点计时。原版分层舞台为富文本提供 `captionTiming`，
调用同一字幕解析器验证台词、选项、插值和停顿。
`AzureNarrative.Documents` 独立测试默认计时、自定义计时、采样和时间键。
`AzureNarrativeStages` 依赖 `AzureNarrativeDocuments` 和 `AzureRuntime`。
分层场景的时间轨、布局和预设校验均在舞台模块内完成。
两个库都能独立于编辑器链接。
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

原生项目可从 `standardPresentation()` 取得现有工厂，再用 `addStage` 和 `addSkin` 添加独立映射。
应用注册入口将整份集合传给 `registerRuntime`。
[运行时测试](../../tests/narrative/NarrativeRuntimeTests.cpp)用 `probe` 舞台和 `caption` 皮肤演示独立装配。
每个导演实例单独创建适配器与皮肤。场景服务只在当前调用内提供对运行实例的访问。

## 编辑器接入

编辑器插件通过 `EditorStageBindings` 按名称注册 `IStageView` 工厂。
将注册表传入 `registerPlugin`，诊断与预览使用相同的工厂集合。
每个视图给出验证用的适配器，再按绝对时间返回一帧数据。
应用可用 `standardStageViews()` 取得标准工厂，并用 `add` 注册与运行端同名的预览实现。
[作者工具测试](../../tests/narrative/NarrativeAuthoringTests.cpp)用自定义舞台限制移动范围，
验证超出范围的改动被拒绝，上一份可用文档得以保留。
若另有原生即时调用，把相同的处理器表传给 `AuthoringBindings::native` 和 `registerRuntime`。
静态检查解析绑定，实际调用由游戏执行。
三维视图持有独立的场景副本，只安装变换和相机。

`StoryDocument` 持有不可变数据和 `IStoryProjection`。
通用投影编译叙事图，时间轴按指令表投影 `cues`。
分层项目使用 `LayeredProjection` 实现原有轨道读写和采样。
舞台表与指令表任一发生变化，编辑器按同一批数据验证候选版本。

在[最小工程](../../examples/narrative/README.md)选择二维或三维启动场景。
通过 `Story Writing` 定位 `close`，将时间指针移到 0.75 秒。
把动作时间键拖到 0.9 秒，画面应回到动作开始前。
撤销会恢复轨道和当前时刻的采样。

## 中断与动画触发

运行采样携带栈深度和当前节点的激活编号。
三维适配器为每层保留当前激活的动画触发进度。
子片段返回时释放更深层的记录，保留原句已经触发的动作。
静态预览的激活编号为零，不派发动画事件。

## 分层预设与可执行图

在二维关卡的库集中声明 `narrativeStage`，将 `adapter` 设置为 `layered-2d`。
舞台根据剧本表是否含 `presets` 选择输入格式。共用一套场景中的图层和界面。
[图与指令](narrative-commands.md)中的 `cues` 和控制节点继续使用同一套端口与参数。

| 剧本表 | 加载与采样 |
|---|---|
| 通用图 | 直接编译为可执行图。二维画面从场景初始状态开始 |
| 带分层预设的第二版剧本 | 先保留原文档，检查预设、角色和时间轨。可执行图接收流程和指令字段 |
| 原视觉小说项目 | 保持原导演和库集。由分层预览读取剧本文档 |

分层预设、`actors`、`tracks`、`timeline`、`blink` 和 `mouth` 由分层采样器解释。
剧本中的 `skin` 校验原场景和立绘布局。舞台表的 `skin` 负责覆盖式对话。
舞台指定机位时使用该机位的偏移与缩放。
目标的位移叠加到当前姿态，缩放相乘，透明度和表情沿用当前采样值。
每次采样从原预设与绝对时间开始。编辑器拖动和撤销不会复用旧文档的姿态。

使用原阅读器页面、鉴赏室、跨关卡链接或独立转场的工程保留原视觉小说导演。
启用新版执行器时，加载器会拒绝未实现的阅读器或演出字段。
项目应先选出需要接入玩法的分层片段，保留其预设、台词和姿态轨。
[最小工程](../../examples/narrative/README.md)的 `legacy.azurelevel` 保留原导演。
`tests/python/test_narrative_stages.py --mode flat --presets` 在测试副本组合两种数据。

`EditorStageBindings::add` 的可选读取函数接收源表、图层快照和编译模式。
读取函数可在重载线程运行。视图工厂只在编辑器线程构造实例。
运行端用 `PresentationBindings::addLoader` 绑定需要保留源文档的舞台。
直接接收通用图的舞台只需注册 `addStage`。
`AzureNarrative.LayeredProgram` 在无编辑器的进程检查同图挂起、读档、分支和姿态。
