# Story Graph 剧情编辑

在工程的 **Window > Package Manager** 中启用 `narrative`。
选择 **Window > Narrative > Story Graph**。面板标识为 `story-writing`。
`editor.language` 选择英文或繁体中文。剧情正文、物体名和项目指令沿用创作内容。

## 创建和挂载

1. 在空面板点击 **Create Story & Attach to Scene**。
   编辑器在工程的 `Assets` 下创建剧情资产，并在当前场景添加空物体 `Story Director`。
   物体上的同名组件引用这份资产。打开的故事已有第一章、第一场和一句对白。
2. 在节点属性中编辑说话者和对白。点击绑定条上的 **Save** 保存剧情资产。
   保存场景可保留组件和引用。编辑器的保存命令也会保存已修改的故事。
3. 点击 Story Graph 工具栏的 **Play**。预览从故事入口开始，视口显示对白、选项和结束按钮。
   点击 **Stop** 回到编辑状态。

通过 **Assets > Create > Story Asset** 可单独创建资产并打开编辑窗口。
在 Project 双击资产，或使用 **Open Existing Story…** 选择文件。
绑定条以 `*` 标记未保存的改动。**Ping** 在 Project 定位文件。
点击 **Bound to** 后的物体名可在层级中选中它。
`Unbound` 表示当前场景没有引用这份资产的导演。
在 **•••** 菜单中选择 **Attach to Scene** 新建空物体，或选择 **Attach to Selected** 使用当前选中的物体。

选中已有导演后，点击 Inspector 的 **Open in Story Graph** 打开其资产。
直接打开文件会固定当前资产。**Open Story… > Follow Scene** 恢复跟随场景。
跟随模式优先保留当前导演，其余按场景顺序选取可用资产。
跟随期间若在 Inspector 改绑，编辑器会保留未保存的故事。保存或还原后再跟随新的引用。
没有独立资产绑定时，编辑器沿用工程原有的 Story 数据表和舞台。

## Story Director 组件

组件类型为 `azure.story-director`，分类为 `Narrative`。

| 字段 | 默认值 | 用途 |
| --- | --- | --- |
| `storyAsset` | 空 | 工程内独立剧情资产的引用，创建时保存资产标识 |
| `playOnAwake` | `true` | 进入 Play 时自动播放 |
| `entryNode` | 空 | 指定起始节点标识。留空时沿用资产入口 |
| `enabled` | `true` | 允许导演参与播放 |

在已有物体的 **Add Component > Narrative** 中添加 `Story Director`。
在 **Story Asset** 选择工程内的 `.story.azluadata` 文件。
引用选择器按 `lua-data` 类型筛选。编辑和播放时还会检查扩展名及 Story v2 内容。

Studio 进入 Play 时，插件将 `StoryDirectorPlayback` 挂载到当前游戏实例。
播放使用磁盘上的剧情。多个导演共享只读程序，各自维护进度和变量。
视口按顺序显示仍在播放的导演。无效引用或入口会产生诊断。
**Simulate** 只进入模拟。**Stop** 随游戏实例释放播放服务。

Story Graph 的 **Play** 预览当前故事的入口。点击旁边的下拉箭头选择 **Play From Here** 可从选定节点开始。
两者使用当前有效编辑内容，可预览尚未挂载或保存的资产。
独立 Player 的工程级叙事沿用原有系统和脚本配置。
自定义运行宿主可向 `game.services()` 挂载同一播放服务，并提供工程资产库。
宿主通过 `active()` 读取当前对白，通过 `advance()` 提交继续或选项。

## 视图与工具

绑定条显示资产、挂载物体、**Ping** 和 **Save**。下方的单行工具栏按当前窗口宽度分配空间。
**Graph** 编辑节点与连线。**Timeline** 预览所选对白的时间进度和关键帧。
分层工程还提供 **Explore** 与 **UI Layout**，可在场景中编辑热点和界面布局。
当工程数据表的图窗口与 **Scene** 共用标签区时，切换到舞台工具会把面板临时停靠到属性栏。
切回 **Graph** 恢复原标签区。手动分栏和浮动窗口保留原位置。
在 **Search nodes...** 中输入节点名、说话者、对白或选项文字可定位匹配节点。**Fit** 显示当前页。

点击右端的 **•••** 打开更多操作。空间不足时，工具栏中放不下的视图和操作也可在这里找到。

| 分组 | 操作 |
| --- | --- |
| Story Data | **Choices** 编辑选项与分支条件，**Variables** 管理变量和引用，**Cast** 编辑分层工程的角色 |
| Tools | **Validate Story** 查看问题并定位节点。**Export Strings**、**Translation Kit** 和分章工具处理工程数据表。**Open Story…** 选择资产，**Revert…** 还原独立资产 |
| View & Sync | **Focus Node** 聚焦所选节点。**Auto Reload** 切换文件监听，**Refresh** 主动读取文件，**Expand** 与 **Dock** 切换展开和停靠布局 |

悬停在菜单项上可查看操作说明或启用条件。独立剧情资产的编辑保存在工作副本中，点击 **Save** 写入磁盘。

## 节点与连线

- 在画布空白处点击右键，搜索并选择节点类型。新节点在点击位置出现并自动选中。
  首次建图时，画布底部显示创建提示。大纲顶部的 **+ Node** 下拉菜单也可建图和插入指令。
  **Dialogue Line** 创建对白。**Choice / Branch** 创建分支。
  **Command / Action** 在独立故事中创建等待动作，可设置秒数。
  工程数据表使用项目声明的指令、参数与出口。
- 右键点击节点可设置入口、复制、从此处播放、断开所有连接或删除。
  按 Delete 可删除所选节点。每份故事至少保留一个节点。
  删除入口后，首个剩余节点成为新入口。
- 拖动输出到输入可连接或改向。独立故事中没有后续连接的对白自动成为结局。
  **+ Add Choice** 新增一个出口。每个选项旁的 **Remove** 同时移除该出口及其连线。
  **Choices** 可调整正文、显示条件、赋值和顺序。
- 点击 **Branches** 下的目标可定位节点。右键点击连线、选线按 Delete 或按 Alt 点击端口可断线。
  左键框选并拖动可移动整组。中键或右键拖动平移，滚轮围绕指针缩放。
  双击节点聚焦。按 F 或选择 **Frame All** 显示当前页。
- 每页按阅读顺序显示 48 个节点。**Pin Node** 可跨页保留来源节点。
  右键点击大纲中的节点可将其移到末尾或删除。
- **Node Inspector** 按左列字段名、右列编辑控件排列。说话者、对白、持续时间与分支共用对齐线。
  窄窗口中，选择 **••• > Node Inspector…** 编辑所选节点。高度充足时，画布下方可直接修改对白。

## 编辑与保存

选项、命令分支和热点需要有效目标。缺少目标时，编辑器保留待连线草稿。
接齐出口后可以保存或播放。**Discard Draft** 恢复草稿开始前的内容与布局。
**Revert…** 经确认后从磁盘重读整份独立资产。
外部程序修改文件后，保存操作会报告冲突并保留当前编辑。
**Refresh** 主动检查源文件。开启 **Auto Reload** 后，面板在空闲时连续两次读到相同内容才应用更新。
工程索引刷新会重新核对绑定。同一份故事的更新由面板的重新加载设置控制。
切换资产前请保存或放弃未完成的修改。

单次建图、移动、连线和批量删除均可整步撤销或重做。
撤销场景挂载时，Project 中的独立文件仍可使用。
独立资产将节点布局存入 `editorPositions`，运行前由加载器分离。
工程级 Story 数据表在编辑通过校验时直接写回，布局保留在会话中。

## 命令与格式

`story.create` 接受下列参数。省略 `destination` 时自动生成未占用的文件名。
`attachToScene` 默认为 `false`。设为 `true` 时，传入 `node` 可指定当前场景中的物体。
新文件保存在 `assets:/` 挂载点，扩展名为 `.story.azluadata`。
文件使用 `schemaVersion = 1` 数据表封装，其中 `value.storyVersion = 2`。

```json
{
  "destination": "Assets/Stories/Opening.story.azluadata",
  "attachToScene": true
}
```

- `story.open` 接受 `asset` 或 `node`。前者为资产标识或虚拟路径，后者为导演物体标识。
- `story.attach` 把当前打开的独立资产挂到场景。传入 `node` 使用已有物体，省略时创建空物体。
- `story.describe` 返回资产、导演、当前文档、布局、修改状态与 `generation`。
- `story.graph.create`、`story.graph.duplicate`、`story.graph.entry` 和 `story.graph.remove` 校验图版本。
  新建节点的 `kind` 可取 `dialogue`、`choice` 或 `command`。坐标 `x`、`y` 使用画布空间。
  独立故事的指令类型为 `Wait`，出口为 `done`。
- `story.save` 保存当前资产。`story.revert` 重读独立文件。`story.scene` 恢复跟随场景。

## 工程舞台与资源

工程级舞台可访问时间轴、探索热点和界面布局。
在探索模式绘制或复制热点后，回到节点图，从热点出口拖线选择目标。
对话或选项连接到活动输入时，故事先触发活动，再返回目标节点。

命令参数和时间线关键帧共用工程资源选择器。已有枚举的字段沿用命令定义中的候选列表。
对字符串字段，使用 `stagePath`、`audioFile`、`assetId` 或 `resourceId` 等名称标明用途。
已知文件扩展名时，列表筛选同类文件。路径、资产编号和场景资源编号分别写入相应的引用值。
文本变量的初值、条件和赋值沿用同样的选择方式。
分层场景的音频源列表仅显示已启用且能解析音频资源的实体。
选择新音源会添加音频事件。再次选择已有音源会切换到对应事件，音量、淡入淡出和移除操作只作用于当前事件。

## 验收

[组件与窗口回归](../../../tests/narrative/StoryDirector.md)记录创建、挂载、交互和播放的验证方法。
共享画布操作见[节点图交互验收](../../../tests/NodeGraphCanvas.md)。
