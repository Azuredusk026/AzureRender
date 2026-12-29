# 视觉小说演出

> 文档类型：运行时模块
> 状态：生效
> 更新日期：2026-12-29
> 适用范围：Story v2 演出、工作台采样和独立 Player 播放
> 源码入口：[导演](../../assets_public/visual-novel/director.lua)、[编辑器采样](../../src/plugins/narrative/authoring/StorySampling.cpp)
> 关联测试：[剧本与预览](../../tests/StoryDocumentTests.cpp)、[双端回放](../../examples/visual-novel/tests/test_replay.py)

## 职责与使用场景

从[项目中心](../tutorials/project-center.md#新建视觉小说)选择「视觉小说」创建车站短篇。
选择[雨线以南](../../examples/after-rain/README.md)可体验标题页、配音、双语、画廊与分章写作。
在 `Story Writing` 选择节点，在 `Dialogue` 中改写对白。
撤销和重做会恢复剧本、检查器字段与演出取样位置。

[演出脚本](../../assets_public/visual-novel/director.lua)负责逐字对话、分支、自动播放与存档。
每个脚本实体独立读取剧本数据。
[手动存档](visual-novel-player.md#阅读和回退)写入前核对卡片上的原始内容。
运行中按节点时间采样图层、灯光和后期。
文本通过 GameUi 的文本接口显示。

## 数据与所有权

项目持有剧本、图层和界面资源。
导演在脚本实例内保存节点时间、分支变量和逐字状态。
编辑器持有独立的[预览样本](../../src/plugins/narrative/preview/LayeredSequencePreview.cpp)。
定位失败时保留上一次成功发布的样本。

### Story Document v2

[Story Document v2 Schema](../../assets_public/visual-novel/story.schema.json) 保持外层 `schemaVersion` 为 1。
内层 `value.storyVersion` 为 2 时，文档必须同时提供 `chapters`、`cast` 和 `skin`。
`chapters[].scenes[].nodes` 维护写作顺序，`cast` 为角色图层组，`actors` 选择节点中的表情与布局。

`story.lua` 提供角色展开、周期表情、主题样式和跨关卡链接校验。
编辑器使用 `StoryDocument` 复用同一套节点、角色和分层命令校验。
`StoryDocument::sample` 从完整预设重算指定时刻，确保拖动预览与运行时采样一致。

`director.lua` 在脚本沙箱内调用 `Story.prepare`。
导演为所有角色图层生成姿态，缺席角色的不透明度为零。
`speakerActor` 从角色表读取显示名与配色。
主题使用 `vn-theme-<主题>`，姓名使用 `vn-color-<色名>`。

角色的 `mouth` 依据当前配音的 RMS 和阈值选取口型。
无配音的句子可以声明 `period`，在逐字期间切换口型。
`blink` 管理眨眼周期。
闭眼在眨眼周期末段生效，同层优先显示闭眼差分。
表情编号 0 使用基础图，其余编号从 1 起索引 `variants`。

## 生命周期与时序

初始化时校验剧本，首帧更新时装配界面并检查关卡返回记录。
每次进入节点时重置节点时钟，下一次更新按帧长推进。
工作台拖动只影响编辑模式的取样时间。
停止播放后，剧本未变时恢复播放前的预览位置。
关闭脚本时停止由导演管理的声源。

## 接口契约

### 剧本结构

数据表的 `value` 包含下列字段。

| 字段 | 约定 |
| --- | --- |
| `id`、`revision` | 故事稳定标识与正整数修订号。存档按二者匹配。 |
| `start`、`nodes` | 起始节点标识与节点数组。节点标识在剧本内唯一。 |
| `presets` | 名称对应完整的图层命令数组。 |
| `variables` | 可选变量初值。类型可为布尔、数字或字符串。 |
| `hotspots` | 可选场景热区。每项指定稳定标识、画布矩形、剧情目标和可选条件。 |
| `charactersPerSecond` | 每秒显示的 Unicode 码点数，默认为 32。 |
| `saveSlot` | 项目存档槽，默认为 `visual-novel`。 |
| `choiceSlots` | 可选按钮数，默认为最多的分支数。可重复列表按可见分支生成按钮，单节点最多 512 项。静态皮肤需要提供相应的按钮。 |
| `messages` | 可覆盖 `saved`、`loaded`、`saveFailed`、`loadFailed`、`audioUnavailable` 与 `ending`。 |

节点包含 `id`、`preset`、`text` 和 `duration`。
说话人使用 `speaker`，或在第二版中使用 `speakerActor`。
`duration` 以秒计，决定自动行进的最短停留时间。
逐字显示完成后才会自动进入下一行。
`next` 指定后继，`choices` 提供读者选项。

```json
{
  "id": "respond", "preset": "dusk", "speaker": "Lin",
  "text": "The monitor is still on.", "duration": 6,
  "choices": [
    {"text": "Answer", "next": "answer", "set": {"answered": true}},
    {"text": "Wait", "next": "wait", "when": {"answered": false}}
  ]
}
```

`when` 中全部条件成立时显示选项或调查点。标量直接表示相等条件。
表达式包含 `op` 与 `value`，比较值与声明类型一致。所有类型支持 `==` 和 `!=`。
数值还可使用 `<`、`<=`、`>`、`>=`。例如 `{"clues":{"op":">=","value":1}}` 要求至少一条线索。
`set` 接受标量赋值，数值可用 `+=` 和 `-=` 调整。也可用 `+` 和 `-` 表示相同操作。
数值和运算结果限制在 ±9,007,199,254,740,991 内。节点的 `set` 只在进入时执行一次。
跨关卡选项在当前变量的副本上计算。关卡交接失败时保留原值，重试时从同一初值计算。
选定分支先应用选项的 `set`，再应用目标节点的 `set`。
变量赋值保持声明类型。自动播放会等待读者选择。
没有可用选项时按 `next` 行进。
无后继时停在结尾，再次继续将重置变量并返回起点。

### 对白、选项与本地化

`player.richText` 启用变色、加粗、注音、停顿、震动和变量插值。文档载入时按声明初值计算文本时长，定位时复用每句的结束时间。实际游戏按当前语言和变量值展开对白。标题短片与剧情过场共用视频控件。

详见[玩家界面](visual-novel-player.md)和[字幕与视频接口](game-ui-media.md)。

Story Writing 的 `Export strings` 和“分章翻译”共用 `story.locale.export`。
[导出与更新译文](visual-novel-player.md#导出与更新译文)介绍分章、复用旧译文与挂载方式。

[选项与分支](story-choices.md)说明目标、条件、赋值与翻译标识。
`story.choice.edit` 按完整选项提交，在移动前核对两个原稿位置。
单字段操作 `story.node.patch` 的 `choice` 索引为 0 至 511。
图编辑器与面板均按原稿索引提交修改。

### 动效与音频

每帧从本节点的完整预设采样。
图层命令采用[运行时协议](../../src/runtime/Layered2DCommands.hpp)。
姿态指令依次指定图项、横纵偏移、不透明度、缩放和差分编号。
`transition` 为进入节点时的插值秒数。
相邻预设的同名目标平滑过渡，新出现的目标采用新值。
差分编号与 `lensWeatherFirst` 在区间结束时切换。
第二版的 `time` 由采样器写入，预设与轨道须省略该字段。
图层柔动、天气与镜头使用同一节点时间。

每个图元可在预设中同时使用两行[网格柔动命令](../architecture/layered-2d.md#网格柔动与粒子分层)。
`["motion","coat",0,2]` 设置摆动和呼吸幅度。
`["deform","coat",5,0,1,0]` 设置发丝、水波、时间倍率与相位。
`["particle","maple",0.9]` 将场景内的落叶透明度设为 0.9。
轨道按命令名与标识配对，每次定位从预设重新计算。
`mesh` 和 `particles` 可通过 `workbench.sequence.seek` 单独切换，切换结果限于预览。

节点的 `transitionEffect` 控制[屏幕转场](../architecture/layered-2d.md#双画面转场)。
仅需要画面溶解时可省略姿态插值 `transition`，单独设置转场时长。
两者同时设置时，入场画面使用插值中的姿态。
导演以离场节点、时刻和逐字状态重算前景与背景。

| 字段 | 约定 |
| --- | --- |
| `kind` | `dissolve` 交叉溶解、`wipe` 灰度擦除、`black` 黑场、`white` 白闪、`chromatic` 色差渐变、`blur` 模糊。 |
| `start`、`duration` | 起点默认 0 秒。时长默认取 `transition`，两者均省略时为 0。终点最多 86,400 秒。 |
| `rule` | 擦除必填，使用场景 `rules` 中的相对文件名。 |
| `amount` | 强度取 0 至 1，默认 1。控制曲线平滑度、遮罩混合、闪光、色散或模糊幅度。 |
| `softness` | 灰度边缘半宽取 0.001 至 0.5，默认 0.06。 |

转场开始前显示离场样本，达到终点后只绘制入场画面。
时长为零或缺少离场节点时直接显示入场画面。
工作台默认以章节顺序中的前一节点末帧作为离场样本。
`workbench.sequence.seek` 可指定 `origin` 与 `originTime` 复现分支。
`mode` 和 `rule` 只覆盖预览，切换节点时清空。

```json
{
  "transition": 0.6,
  "transitionEffect": {"kind": "wipe", "rule": "curtain.png", "duration": 0.6, "softness": 0.05},
  "tracks": [{
    "from": ["camera", 0, 0], "to": ["camera", 12, -2],
    "start": 0, "end": 5, "ease": "smooth"
  }],
  "blink": {"item": "operator", "period": 3.4, "closedFor": 0.13, "variant": 1},
  "mouth": {"item": "operator", "period": 0.18, "variant": 2},
  "audio": [{"entity": "rain", "volume": 0.36, "fadeSeconds": 0.8}]
}
```

每条轨道的起止指令作用于同一预设目标。
支持 `linear` 与 `smooth`，时刻以节点内秒数计。
预设中 `pose` 的差分编号定义待机表情。
同图项闭眼期间优先显示闭眼差分。

音频实体挂载 `azure.audio-source`，由项目提供音源。
每个节点按起点排序填写声源、音量和播放区间。
起点省略时为零，`duration` 指定本次播放的秒数。
区间包含起点，到达终点即停声。

连续背景音乐可以沿用同一声源，音量经混音器渐变。
配音或限时片段在新键处重新起音。
[声音片段](visual-novel-player.md#声音片段)说明读档定位、声道和历史重听。
音源不可用时，界面显示状态，剧情仍可前进。

### 交互与存档

带 `player` 的 v2 工程使用[玩家界面和阅读进度](visual-novel-player.md)。下表列出轻量皮肤的固定控件。

RmlUi 控件的 `data-action` 与项目输入动作同名。
显示元素须提供 `vn-speaker`、`vn-text` 与 `vn-status`。
`vn-auto` 控件使用 `active` 样式表示自动状态。
显示选项用 `vn-choice-1` 起连续编号。

| 动作 | 推荐绑定 | 行为 |
| --- | --- | --- |
| `vn-next` | 继续按钮、空格 32 | 首次补全本行，再次进入下一行。 |
| `vn-auto` | 自动按钮 | 切换自动行进。 |
| `vn-choice-1` 至 `vn-choice-4` | 可见选项按钮 | 应用变量并转入对应分支。 |
| `vn-save`、`vn-load` | 存读按钮、S 83、L 76 | 写入或显式恢复本项目存档。 |

## 线程与同步

脚本在游戏更新中调用 `self:ui_layers`，一次提交 1 至 320 条画面命令。
其后可以依次追加一条 `regions` 和一条 `transition`。离场画面省略两者。
末尾可追加一条 `["transition", kind, progress, amount, softness, rule, outgoing]`。
离场数组 `outgoing` 以 `reset` 开头，包含 `time`，最多 320 条。
进度取 0 至 1，离场数组只接受单层画面命令。
[命令解析器](../../src/runtime/Layered2DCommands.hpp)校验整批参数后替换状态。
任一条指令失败时，上一批状态仍然有效。
[图层资源](../architecture/layered-2d.md#帧状态与图形资源)按在途帧分配，栅栏完成后才更新对应的灯光缓冲。

## 序列化与兼容

剧本省略 `storyVersion` 或将其设为 1 时使用第一版规则。
第二版通过角色表展开立绘，并由导演写入演出时钟。
读档前校验故事标识、修订号、节点、变量名与类型。
项目使用的存档槽由 `saveSlot` 指定。

常规启动从起点开始，读者可手动读档。
存档包含当前节点、时间、逐字状态、变量和过渡来源。
缺失或不兼容时维持当前节点，并显示读档反馈。

第二版的 `links` 为每项链接声明 `level`、`returnLevel` 和 `resume`。
节点或选项用 `link` 选择目标，成功写入交接存档后切换关卡。
目标关卡用 `Story.arrive` 取得变量，用 `Story.finish` 返回。
导演首次更新时消费返回记录，从 `resume` 指定的节点继续。

## 平台行为

本页的实机范围为 Windows x64 的 Vulkan 编辑器和独立 Player。
Android 的触控、打包与帧时未列入本次验收。

## 使用示例

### 项目装配

项目挂载保存剧本与界面，公共挂载提供演出脚本。
脚本实体使用以下组件。

```json
{
  "azure.script": {
    "type": "azure.script", "version": 2,
    "data": {
      "asset": "engine:/assets_public/visual-novel/director.lua",
      "librarySet": "assets:/story.azlualibs"
    }
  },
  "azure.game-ui": {
    "type": "azure.game-ui", "version": 1,
    "data": {"asset": "assets:/platform.azure2d"}
  }
}
```

在[分层场景](scene-2d.md#分层场景)中用 `ui` 引用对话界面。
让 `skin.ui` 使用相同的相对路径。
按[脚本数据表](scripts-gameplay.md#lua-数据表)建立清单。
`story.azlualibs` 使用以下内容。

```json
{
  "schemaVersion": 2,
  "libraries": ["engine:/assets_public/visual-novel/story.lua"],
  "tables": [{"name": "story", "asset": "assets:/story.azluadata"}]
}
```

`story.azluadata` 是带版本封装的 JSON 文档。
[车站示例](../../examples/visual-novel/README.md)展示项目和公共挂载的分工。
安装目录随公共资源提供导演与角色库。
[仪表夹具](../../examples/visual-novel/tests/panel.azluadata)保留第一版剧本的用法。

### 定点预览与验证

在数据表的 `value` 设置 `"preview":{"node":"respond","seconds":1.5}`。
首次更新后停在指定节点与时刻，采用本节点的视觉预设。
固定预览使用初始变量与当前节点的赋值。
固定预览期间停止音频，选择与存档保持静止。
删除预览字段后恢复正常演出。

工作台的 [Sequence Preview](workbench-presets.md#预览和保存) 可直接定位节点内时间。
节点含屏幕转场时，预览默认以大纲中的上一节点为来源。
在 `From` 选定离场节点，或用 `workbench.sequence.seek` 的 `originTime` 指定离场时刻。
播放时使用实际进入当前节点前的画面。

### 写作工作区

编辑器的 `Story Writing` 面板把章节、片段和节点显示为同一份大纲。
`story.describe` 读取绑定状态。未配置剧本时返回 `bound = false`，面板显示空状态，写入操作保持禁用。
已配置的表无法读取时，面板显示错误。修复文件后点击 `Refresh story` 重新读取。
节点检查器编辑说话人、台词、表情差分、氛围预设和过渡时长。
选择节点会调用 `LayeredSequencePreview`，视口立即采样该节点的时间零点。

`Story Graph` 复用 `AzureUi::NodeGraphCanvas`。
图卡显示节点关系，输出端口显示 `when` 条件和 `set` 赋值。
点击图卡会同步大纲、检查器和分层视口。
[剧本检查](story-checks.md)列出资源、分支和变量问题。
可以[在图中浏览长篇剧本](story-checks.md#浏览长篇剧本)，沿分支跳转并返回。
用“定位到这句”将选中的节点带回写作面板。

[章节文件](story-chapters.md)说明项目拆分与跨章节修改。
[布局编辑](story-layout.md)说明如何在视口调整界面和立绘区域。
[角色与立绘](story-cast.md)支持新建立绘层、映射已有图层和转移角色关键帧。

[剧本变量](story-variables.md)说明如何设置初值、定位引用和编排每句的赋值。

写作操作通过 `story.node.patch`、`story.timeline.key`、`story.hotspot.edit` 等命令进入 `EditRegistry`。
操作先校验 `StoryDocument`，再写回现有 `.azluadata` 数据表。
编辑器历史记录保存原始字节，支持撤销和重做。重新打开文档后读取已保存的剧本。
在 `Writing` 页顶部选择 `Play current node`，可定位当前节点并打开 `Render Pipeline Workbench`。
工作台可继续检查 2D 法线打光、雨滴、景深、Bloom、LUT 与镜头通道。

写作工作区提供节点新增、删除和重排。
在[编辑选项](story-choices.md#在写作面板编辑)中选择去向、调整顺序并设置条件和赋值。
角色库、命名表情、主题、音频淡入淡出和工作台 Draft Preset 由检查器绑定。
立绘可在视口中拖动位置，按住 Shift 同步调整缩放，操作沿用 `EditRegistry` 历史。

### 外部修改与试玩

打开 `Story Writing`，选择 `Refresh story` 可重新读取剧本与分层场景。
`Auto reload` 为当前文档开启自动检查，默认关闭。
在写作面板可见且空闲时，后台约每半秒检查一次绑定文件。
检测到差异后至少间隔 130 毫秒再次读取。两次字节一致才解析候选。
输入文字、拖动、时间轴播放、构建和试玩期间暂停应用候选。

主表与每个章节文件各限 4 MiB，章节模块合计至多 32 MiB。分层场景上限为 8 MiB。工程结构、迁移和冲突恢复见[分章节视觉小说工程](story-chapters.md)。
文件时间和长度保持不变时仍能发现字节变化。
两个文件一起通过数据表、场景、节点引用与取样检查后，编辑器才切换到新版本。
编辑器以切换时的节点、秒数、入场分支和预览开关重采样。
目标节点已删除时回到新剧本的入口。入场节点已删除时解除该分支指定。
格式错误和不兼容的[图形资源绑定](../architecture/layered-2d.md#编辑器中的参数更新)会显示诊断并保留上一帧。
调整纹理、粒子数量或画布大小后，保存编辑工作并重新打开工程。

编辑、撤销、重做和试玩前，编辑器检查挂载引用以及剧本和场景的原始字节。
编辑器只向项目挂载写入剧本。`engine:/` 下的共享数据表仅供读取和预览。
发现外部改动时保留磁盘文件和历史记录。

恢复原始字节可以重试。接受有差异的外部版本会结束连续编辑，
清除该文档内的剧本写作与时间轴定位记录，保留其他场景操作的撤销与重做。

`Play current node` 用[实例数据表快照](scripts-gameplay.md#运行实例的数据表预览)启动当前节点。
导演停在当前游标位置。停止后返回编辑样本。整个过程保留项目剧本的字节与写入时间。
`Play story` 按项目入口运行完整流程。

### 试玩时观察变量

选择 `窗口` 中的 `运行诊断`，进入试玩。脚本变量表列出节点、字段名、类型和当前值。
[导演脚本](../../assets_public/visual-novel/director.lua)公开当前节点、时间、定点预览标志和剧本变量。
选择暂停可以固定取样时间。单步执行一次游戏逻辑并保持暂停。

选择固定参考值后，表内同时显示参考值和当前值。只看变化会隐藏相同的字段。
更新参考值可从当前位置重新比较，清除参考值则恢复单列观察。
在站台模板中，从 `pan` 开始，在灯下调查一次，`clues` 从 0 变为 1。
返回站台并再次点击灯，数值条件选择另一条路径，`clues` 变为 2，`lit` 变为 `true`。
停止试玩会销毁参考值。脚本可以自行选择其他字段，见[脚本变量观察](scripts-gameplay.md#脚本变量观察)。

### Story Timeline

在编辑器的剧本面板切换到 `Story Timeline`，选择节点。
时间标尺按节点内的绝对秒数显示。最右端覆盖台词时长、逐字显示时间、过渡终点和所有关键帧。
单击标尺定位，按住拖动可连续取样。`Preview` 从游标位置开始，`Pause` 保留样本，`|<` 回到零秒。
拖动游标时不运行导演，不写入存档，也不播放声音。音频栏显示当前时段内的声源。
按 `Preview` 后，编辑器独立读取关卡音源，通过 `AudioRuntime` 试听。可用 `Listen` 切换试听。
暂停、回拖、切换节点或离开剧本面板时释放试听声源。
项目播放时，导演按同一组起点和终点调度实际音频。

| 轨道 | 控制对象 | 取样方式 |
| --- | --- | --- |
| `Camera` | 当前镜头的横纵偏移 | 由下一键指定插值曲线 |
| `Pose` | 所选角色的位移、缩放、不透明度 | 同组图层一起运动 |
| `Expression` | 所选角色的表情名 | 保持最近一键，覆盖周期口型与眨眼 |
| `Transition` | 节点入场的屏幕效果 | 菱形控制起点，右端手柄控制时长 |
| `Audio` | 音频实体、声道、音量、渐变与时长 | 同一实体取最近已到达的键，过期后保持静音 |

按轨道名旁的加号在游标处插入，或在轨道空白处双击。
拖动菱形会用临时剧本重算视口。释放时通过 `story.timeline.key` 校验和提交一次，按 Esc 可取消。
双击菱形或选择 `Edit key` 修改参数，`Delete` 移除选中的键。
每个节点有一个入场转场。添加另一段转场时，在后继节点设置入场效果。
同一秒可为不同角色和不同声源设键，同一对象的同一轨道只接收一键。
在角色下拉框切换姿态轨和表情轨的对象。存在多个声源时，用 `Audio` 选择当前编辑的音轨。
较宽的面板提供 `From`，可用另一条入场分支的末帧预览转场。

在音频键检查器用 `Mix channel` 选择配音、音效或音乐。
勾选 `Limit duration` 后可在 `Duration (s)` 设定片段时长。
也可拖动片段右端的手柄直接写入时长，按 Esc 取消。
若手柄与相邻菱形过近，用检查器修改数值。

音轨按节点时间范围裁切。未限时的同源音乐增益键沿用当前播放位置。
文件不超过 1 MiB 且解码后不超过 524,288 个声道样本时，面板读取原音频，缓存 384 段峰值并绘制包络。
较大素材保留增益控制条，试听沿用运行时解码策略。拖动标尺会停掉试听。
工作台更换节点时，已打开的时间轴沿用新的节点、时刻与转场来源。

`timeline.camera`、`timeline.pose`、`timeline.expression` 按 `time` 升序排列，合计最多 320 键。
曲线 `linear` 为线性，`smooth` 使用平滑三次曲线，`hold` 保持前一键直至到达下一键。
首键前保留预设与节点配置，末键后保持最后一个值。
编辑原有连续镜头轨时，将 `tracks` 中的镜头区间转换为等价的关键帧，其余区间保留。
同一节点的镜头区间与 `timeline.camera` 互斥。
转场和音频使用原有的 `transitionEffect` 与 `audio`，以 `start` 记录起点。

```json
{
  "timeline": {
    "camera": [
      {"time": 0, "offset": [0, 0]},
      {"time": 1, "offset": [24, 0], "ease": "smooth"}
    ],
    "pose": [{"time": 0.45, "actor": "guide", "offset": [12, 0], "scale": 1, "opacity": 1}],
    "expression": [{"time": 0.65, "actor": "guide", "expression": "smile"}]
  },
  "audio": [{"entity": "signal-relay", "start": 0.43, "volume": 0.42, "fadeSeconds": 0.002}]
}
```

### 视口热区

在剧本面板选择 `Explore` 和来源节点。移动时间游标可检查镜头运动中的位置。
按 `Draw new` 后在视口拖出矩形，`Draw copy` 沿用所选热区的触发条件、图层与目标。
拖动矩形内部可平移，拖动四个角可缩放，支持反向框选。
按 Esc 取消，松开鼠标提交一项 `story.hotspot.edit`。撤销和重做同时恢复文件与工作台。
同一矩形可对应多个条件分支。视口按剧本顺序排布标签，点击标签可直接切换到该分支。
面积不足以显示的标签可从下拉框选择。编辑时可查看所选节点上的所有条件分支。

`Caption` 设置标题，`On node` 指定来源，`Go to` 指定目标，`Follow` 指定跟随图层。
`Conditions` 和 `On click` 分别编辑显示条件与点击后的变量修改。按 `Apply` 提交，`Reset` 还原未提交的字段。
`Delete` 删除所选热区。使用中的变量须先解除引用。

```json
{
  "id": "light-beacon", "source": "pan", "node": "signal", "layer": "beacon",
  "label": "Light signal", "rect": [534, 72, 80, 122],
  "when": {"clues": {"op": ">=", "value": 1}},
  "set": {"clues": {"op": "+=", "value": 1}, "lit": true}
}
```

`hotspots` 最多有 256 项。`rect` 依次填写左、上、宽、高，均使用场景设计像素。
矩形须完全位于设计画布内，宽高为正数。`source` 省略时对所有节点生效。
省略 `layer` 时按画布居中覆盖和镜头缩放计算位置。
指定图层时，矩形跟随镜头、图层视差、深度投影、位移和绕图元中心的缩放。
局部网格柔动保留刚性点击区。图层全透明时，跟随它的点击区不接收指针。
[共享投影](../../src/assets/Layered2DProjection.hpp)为编辑器提供逆变换，也用于 Player 的点击布局。

运行中导演筛选当前节点和变量允许的热区，在 `ui_layers` 的可选转场指令前发送 `regions`。
[GameUi](../../src/runtime/GameUi.cpp)在对话控件下方放置 RmlUi 元素，按实际渲染尺寸更新矩形。
类名为 `azure-region` 和 `azure-region-label`，标题按纯文本转义。
指针在同一控件上按下与释放后，点击动作进入下一次固定更新，导演读取 `ui-region:<id>`，复查条件并应用 `set`。
可选快捷键 `vn-hotspot-1` 触发当前列表中第一个可用热区。

### RmlUi 皮肤契约

对话界面由 `skin.ui` 指定 RmlUi 文档，由 `skin.root` 指定根元素。
皮肤文档保留 `vn-speaker`、`vn-text`、`vn-status`、`vn-choice-1` 至 `vn-choice-4` 和存读控件。
主题通过 `skin.themes` 声明可用名称，节点的 `theme` 只选择已声明主题。
替换 `skin.ui` 与对应样式资产即可换用界面风格，导演仍使用同一组控件契约。

### 跨玩法节点

节点或选项使用 `link` 选择 `links` 中的关卡交接配置。
导演把变量写入交接存档，目标关卡调用 `Story.arrive`，返回时调用 `Story.finish`。
最小样例覆盖成功交接、拒绝后继续选择和返回 `resume` 节点，验证见 `story_test.lua`。

### 发布独立游戏

使用通用[项目发布面板](game-publishing.md#构建游戏)打包当前项目。
剧本、资源映射、主题和配乐来自所选游戏挂载。
分层着色器、公共角色库和导演脚本取自同一 Release 安装树。
自检从项目声明的起始关卡进入游戏。

试玩使用项目 `.azure/playtest` 下的独立存档。
可检查热区首次点击和重复点击，验证变量分支。
交付时分发完整目录或校验过的 ZIP。

## 诊断与排错

预览列表为空时，核对脚本组件的 `librarySet`、`story` 表名和数据表路径。
若选择角色后图层消失，检查角色出场声明、图项标识与差分编号。
校对图像时，先请求截图，再于下一步查询 `render.layered2d`。
[只读查询](../../src/app/AzureRenderValidation.cpp)在下次绘制前返回刚才使用的相机、姿态、灯光和后期参数。

## 验收与证据

[Lua 契约](../../examples/visual-novel/tests/check_director.py)覆盖两版剧本和交接存档。
[双端回放](../../examples/visual-novel/tests/test_replay.py)检查读回图像与逐帧采样。
[屏幕转场验收](../acceptance/visual-novel/2026-12-28-screen-transitions.md)保留端点、同时间参照和中间帧。
[网格柔动与粒子验收](../acceptance/visual-novel/2026-12-28-mesh-particles.md)记录前后遮挡、柔动分量和视口切换结果。

[调查与发行验收](../acceptance/visual-novel/2026-12-28-exploration.md)覆盖视口框选、四角缩放、跨帧指针命中、变量存档和中文路径发行包。
[发布面板验收](../acceptance/visual-novel/2026-12-28-editor-publish.md)记录自检缩略图、文件复核、试玩与失败恢复。
[模板验收](../acceptance/visual-novel/2026-12-28-template.md)跟踪新建项目、改写、撤销、重做和解压后的实际分支。
[热重载验收](../acceptance/visual-novel/2026-12-29-reload.md)核对同时间戳改稿、光照变化、错误恢复和定点试玩。
[脚本变量验收](../acceptance/visual-novel/2026-12-29-watch.md)核对暂停单步、参考值、调查分支和定点试玩的运行状态。

[音频片段验收](../acceptance/visual-novel/2026-12-29-audio-cues.md)记录时长编辑、留白、同源重启和历史重听。
[多轨时间轴验收](../acceptance/visual-novel/2026-12-28-timeline.md)记录拖动时取样、单步撤销、重新打开与播放比较。

按[车站示例](../../examples/visual-novel/README.md#回归入口)运行编辑器和 Player 的 GPU 测试。
比较相同时刻的曲线、表情与转场，记录调度回执和截图。

## 参考来源

资源约定见 [Story Schema](../../assets_public/visual-novel/story.schema.json)。
[角色库](../../assets_public/visual-novel/story.lua)负责角色展开、界面主题与跨关卡交接。
[剧本文档](../../src/plugins/narrative/authoring/StoryDocument.cpp)负责编辑器校验、章节顺序和序列化。
