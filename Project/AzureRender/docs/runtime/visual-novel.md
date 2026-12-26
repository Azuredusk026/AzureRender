# 视觉小说演出

[演出脚本](../../assets_public/visual-novel/director.lua)负责逐字对话、分支、自动播放与存档。
每个脚本实体独立读取剧本数据。
运行中按节点时间采样图层、灯光和后期。
文本通过 GameUi 的文本接口显示。

## 项目装配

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
    "data": {"asset": "assets:/story.rml"}
  }
}
```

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
[小型仪表夹具](../../examples/visual-novel/tests/panel.azluadata)包含完整剧本。
项目可将同一演出脚本复制到包内挂载，再引用该文件。
正式安装目录随公共资源安装脚本。

## Story Document v2

[Story Document v2 Schema](../../assets_public/visual-novel/story.schema.json) 保持外层 `schemaVersion` 为 1。
内层 `value.storyVersion` 为 2 时，文档必须同时提供 `chapters`、`cast` 和 `skin`。
`chapters[].scenes[].nodes` 维护写作顺序，`cast` 为角色图层组，`actors` 选择节点中的表情与布局。

`story.lua` 提供角色展开、周期表情、主题样式和跨关卡链接校验。
编辑器使用 `StoryDocument` 复用同一套节点、角色和分层命令校验。
`StoryDocument::sample` 从完整预设重算指定时刻，确保拖动预览与运行时采样一致。

Story v2 仍使用现有 `director.lua` 的 B1/B2 输入、音频、存档和后期命令契约。
候选脚本不会替换已验收的导演脚本，新增库通过 `librarySet` 单独挂载。

## 剧本结构

数据表的 `value` 包含下列字段。

| 字段 | 约定 |
| --- | --- |
| `id`、`revision` | 故事稳定标识与正整数修订号。存档按二者匹配。 |
| `start`、`nodes` | 起始节点标识与节点数组。节点标识在剧本内唯一。 |
| `presets` | 名称对应完整的图层命令数组。 |
| `variables` | 可选变量初值。类型可为布尔、数字或字符串。 |
| `charactersPerSecond` | 每秒显示的 Unicode 码点数，默认为 32。 |
| `saveSlot` | 项目存档槽，默认为 `visual-novel`。 |
| `choiceSlots` | 可选按钮数，默认为最多的分支数，上限为四个。 |
| `messages` | 可覆盖 `saved`、`loaded`、`saveFailed`、`loadFailed`、`audioUnavailable` 与 `ending`。 |

节点包含 `id`、`preset`、`speaker`、`text` 和 `duration`。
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

`when` 中所有变量都相等时显示该项。
选定分支先应用选项的 `set`，再应用目标节点的 `set`。
变量赋值保持声明类型。自动播放会等待读者选择。
没有可用选项时按 `next` 行进。
无后继时停在结尾，再次继续将重置变量并返回起点。

## 动效与音频

每帧从本节点的完整预设采样。
图层命令采用[运行时协议](../../src/runtime/Layered2DCommands.hpp)。
姿态指令依次指定图项、横纵偏移、不透明度、缩放和差分编号。
`transition` 为进入节点时的插值秒数。
相邻预设的同名目标平滑过渡，新出现的目标采用新值。

```json
{
  "transition": 0.6,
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
打字时口型按周期切换，同图项闭眼期间优先显示闭眼差分。

音频实体挂载 `azure.audio-source`，由项目提供音源。
每个节点声明当前需要的声源及音量。
跨节点保留的声源连续播放，音量经混音器渐变。
离开名单的声源按原渐变时长降至零后停止。
音源不可用时，界面显示状态，剧情仍可前进。

## 交互与存档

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

每次打开项目从起点开始，读者可手动读档。
存档包含当前节点、时间、逐字状态、变量和过渡来源。
读档前核对版本、节点引用与每项变量的类型。
缺失或不兼容时维持当前节点，并显示读档反馈。

## 定点预览与验证

在数据表的 `value` 设置 `"preview":{"node":"respond","seconds":1.5}`。
首次更新后停在指定节点与时刻，采用本节点的视觉预设。
固定预览使用初始变量与当前节点的赋值。
预览期间停止音频，选择与存档保持静止。
删除预览字段后恢复正常演出。

以下命令使用 Player 的 Lua 共享库运行[合同测试](../../examples/visual-novel/tests/check_director.py)。
测试覆盖分支、中文与表情、五项输入、渐变及定点采样。

```powershell
python -B examples/visual-novel/tests/check_director.py build/ninja-msvc-release/lua.dll
```
