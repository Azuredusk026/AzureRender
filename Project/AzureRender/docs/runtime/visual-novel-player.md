# 玩家界面和阅读进度

[演出导演](../../assets_public/visual-novel/director.lua)读取 Story Document v2 的 `player` 配置。[阅读界面](../../assets_public/visual-novel/reader.lua)管理页面和输入，[历史记录](../../assets_public/visual-novel/journal.lua)保存对话进度。基础控件见[游戏界面列表和位图](game-ui-lists.md)。

## 接入工程

1. 在脚本库清单中依次引用 `story.lua`、`journal.lua`、`localization.lua`、`reader.lua`，挂载名为 `story` 的数据集。入口脚本为同一引擎目录下的 `director.lua`。
2. 在文档顶层配置 `player.title`，可选 `subtitle` 和 `pageSize`。页面容纳 1 至 6 个存档，`saveSlots` 指定 1 至 96 个槽位。存档前缀 `saveSlot` 最长 57 字节，给独立的进度和偏好设置保留后缀。
3. 为导演实体配置 `azure.game-ui` 和 `azure.window-presentation`。RML 定义标题、对话、设置、存读、历史、鉴赏、覆盖确认和隐藏恢复控件。键盘与指针映射到同一组 `vn-*` 动作。
4. 用 `ui_repeat` 克隆选项、存档卡片、历史行和画廊封面。`vn-choose` 读取当前可见行，因此筛选掉的条件分支不占序号。超出容器高度时滚动浏览。静态皮肤继续使用 `vn-choice-N`。

## 阅读和回退

启动时显示标题。开始故事时初始化变量，进入节点时应用一次 `set`，抵达句尾时写入全局已读和解锁记录。

继续游戏读取自动槽。进入节点、回退和返回标题时更新自动槽。快存和快读共用独立的快速槽。

手动保存与快存从游戏帧申请预览。卡片包含章节、系统本地时间、当前对白和 192 × 108 缩略图。弹出面板前取得缩略图，截图暂不可用时仍可保留进度。

已占用的手动槽需要确认覆盖。写入失败保留上一份有效存档。读取前检查剧本标识、修订号、节点、时间与所有变量的名称和类型。

历史记录按最近对话优先排列，每页 18 行。每行从该节点的首个 `channel = "voice"` 声源重听。

跳转和回退先恢复变量、节点、逐字状态、自动模式、节点时间、转场来源及采样时间。再从姿态预设重算图层。跳转截去后续历史，全局已读和解锁记录保留。

配置时长的语音从节点对应的偏移量开始，超过时长时保持静音。其他已触发声源从头播放。实时历史由 `backlogLimit` 控制，默认 128 条，最多 512 条。存档在单槽 1 MiB 预算内保留最近 64 条以内的前序记录，受变量数量与字符串体积约束。

## 鉴赏和设置

`gallery` 每项包含唯一 `id`、`type`、资源 `asset` 和可选显示名 `title`。指定 `unlock` 时在该节点读完后解锁。

| 类型 | 预览方式 |
| --- | --- |
| `cg` | 载入项目挂载下的图片，点击封面全屏查看。 |
| `bgm` | 由 `entity` 定位音源，按 `volume` 与音乐总音量试听。退出时停声。 |
| `scene` | 用 `node` 指定单句，或用 `sequence` 指定一组节点。封面由 `asset` 指定。 |

### 场景回放

`sequence` 是 1 到 512 个节点标识组成的有序列表。
同一条目只能填写 `node` 和 `sequence` 中的一项。
多句回放使用独立时钟和变量，从剧本初值开始。
解锁条件请选用读者已经看完这组内容的节点。

```json
{
  "id": "transmission",
  "type": "scene",
  "sequence": ["call", "charts", "code", "answer"],
  "asset": "assets:/radio.png",
  "title": "来自海上的呼号",
  "unlock": "answer"
}
```

每句应用本节点的 `set`，按当前语言和局部变量显示全文。
返回上一句时恢复对应变量，重复进入可保持原值。
场景回放只执行指定顺序的画面与音频演出。
分支、热区、过场跳转、全局已读和进度存档由正式剧情处理。

每句停留至少 1 秒，时长覆盖节点和已标注长度的语音。
连续播放时沿用背景音乐，并按剧情设定衔接转场。
暂停冻结时钟和音源，重播从第一句重新启动声音。
最后一句结束后保留末帧，可返回鉴赏室或重播。

皮肤使用 `vn-scene-controls` 包裹序号和播放控件。
`vn-scene-index` 显示当前序号。
请在项目输入表登记 `vn-scene-prev`、`vn-scene-next`、`vn-scene-pause` 和 `vn-scene-restart`。
示例见[鉴赏界面](../../examples/after-rain/assets/dialog.rml)。

### 阅读和显示偏好

音频事件的 `channel` 取 `bgm`、`se` 或 `voice`，未填写时按音效处理。设置页分开保存三路音量、逐字速度、自动间隔、跳过模式和显示参数。

自动播放等待文字显示完毕、节点最短时长、语音结束与阅读间隔。跳过模式支持仅读过的内容和全部文字，遇到可用分支时等待选择。

独立 Player 提供窗口分辨率与跟随显示器的无边框全屏。编辑器预览保留宿主窗口控制权。

## 语音、口型和打字提示

为配音实体添加 `azure.audio-source` 和启用 `meter` 的 `azure.audio-mix`。音频处理器在滤波后、音量和空间混音前测量 RMS。演出读取当前说话者已开始播放的 `voice` 声源，选择测量值的最大值。音量滑块不会改变口型。

角色的 `mouth` 指定 `expression` 与 `threshold`，阈值默认 0.018。可配对设置更高的 `peak` 与 `peakExpression` 表示重音。

静音、等待音频和离线定位均保留基础表情。未配音台词仅在配置了 `period` 时按周期切换。显式表情关键帧优先。

语音事件的可选 `duration` 填写音源实际秒数，配合 `start` 确定读档和跳转时的播放偏移。回顾页面可以逐行重听，并在返回时恢复被占用声源的播放位置。

`player.blip` 配置独立的短音源 `entity`、音量 `volume` 和最短间隔 `interval`（0.025 至 1 秒）。仅在无配音台词出现新文字时触发，受音效音量控制。手动整句显示、跳过和冻结预览期间保持静音。

## 富文本与语言

`player.richText` 打开[字幕语法](game-ui-media.md)。

```text
听。[pause=0.22]海上有盏[color=#ffc071][ruby=dēng]灯[/ruby][/color]，[b]三短一长[/b]。
```

在对白和选项里写 `{signals}` 可插入已声明的变量。打字速度作用于展开后的文字，句内停顿计入阅读时间。选项、历史、场景摘要与存档卡片显示纯文本。历史和卡片使用各自的变量快照。

### 配置本地化

1. 在 `localization` 中设定 `source` 和 `languages`。每种语言有唯一的 `id` 和显示名 `name`，译入语言还要填写 `table`。工程最多提供 32 种语言。语言 ID 可以使用字母、数字、连字符和下划线。
2. `labels` 以 RML 叶元素 ID 为键，`phrases` 保存设置单位和状态提示的原文。标题、章节、场景、角色名、节点文本、选项、热区标签、鉴赏条目和消息直接取自相应的剧本字段。
3. 在 Story Writing 点击 `Export strings`。每次导出在工程的 `Translations` 目录创建独立的 `strings-N.azluadata`。译者修改 `value.locale` 和 `value.strings`，保留键名、变量和标签配对。译文放入资产目录后，将译入语言的 `table` 作为 `.azlualibs` 的表名。
4. 示例见[脚本清单](../../examples/after-rain/assets/story.azlualibs)和[英文表](../../examples/after-rain/assets/en.azluadata)。
5. 在设置页放置 `vn-language-value`，按钮绑定 `vn-language-prev` 与 `vn-language-next`。切换后立即刷新静态标签和当前对白，依次打开历史、存档和鉴赏时按当前语言重新解析。语言偏好写入独立的 `-lang` 槽，读取游戏进度保持当前语言。

翻译表必须匹配剧本 ID 和语言 ID。修订号用于译者核对。缺失的键使用源语言。

选项的键为 `choice/节点ID/选项ID`，以创作时的选项 ID 为准。已有数据缺少 ID 时沿用从 1 起算的原始序号。条件筛选仅改变可见行号。编辑器给新选项分配稳定 ID，在带本地化的文档删除行前固化旧序号。

## 标题短片与节点过场

`player.trailer` 配置标题短片，`nodes[].movie` 配置进入节点时播放的过场。两者使用相同的对象字段。挂载路径 `asset` 指向本地 MP4。

可选的 `entity` 指定独立音源，`volume` 在 0 至 1 之间并受背景音乐音量控制。`skippable` 默认开启。视频解码和平台范围见[游戏界面文字与视频](game-ui-media.md)。

标题按钮绑定 `vn-trailer`。在 `vn-cinema` 覆盖页中放置 `azure-bitmap` 元素 `vn-movie`，设置 `vn-video-toggle` 和 `vn-video-skip`。

播放过场时暂停剧情时钟和声音。播放结束、允许跳过时退出或解码失败后回到先前页面。恢复存档和回退直接恢复节点进度。
