# Animator 动画控制器

在工程 `.azureproject` 的 `plugins` 数组中加入 `"animator_graph"`。
重新打开工程后选择 **Window > Animation > Animator**。
已有 CMake 缓存时，将 `AzureAnimatorGraphEditor` 加入 `AZURE_EDITOR_PLUGINS` 并重新配置。

## 创建与打开控制器

**Assets > Create > Animator Controller** 在当前项目目录中创建并定位 `.azureanim` 资产。
双击资产即可编辑。打开已保存的未绑定控制器，选中带动画片段的模型，
点击 **••• > Attach to Selected** 即可添加或更新动画器。Inspector 中的 **Open in Animator** 打开对应对象的控制器。
面板顶部显示资产路径与绑定对象。点击对象名切换选择，点击 **Ping** 定位资产，点击 **Save** 写回。

空面板提供 **Create Animator Controller & Attach** 与 **Open Existing…**。
前者创建含 `Idle` 状态的控制器，默认使用第一个动画片段。
选中场景对象时，编辑器自动添加或复用 `azure.animator`。
绑定要求模型至少有一个动画片段。缺少片段时保留组件与未绑定资产，选择合适的模型后可继续挂载。
后者列出项目内的控制器，也可通过 **Browse…** 选择挂载目录中的文件。

运行时组件的动画资源类型接受 `.json` 文件。
首次绑定时，编辑器在控制器旁生成同名的 `.azureanim.json` 运行时副本。
配对文件通过 `editorRuntimeCopy` 标记，内容保持一致，请一同移动。
组件引用运行时副本，双击副本或通过 Inspector 打开时均回到控制器。
写回前核对两个文件，在写入后验证索引。
发布失败时恢复原文件。外部变动会阻止覆盖。

工具栏右端的 **•••** 菜单提供资产操作与历史记录。
点击 **Scene Controller** 读取选中节点的 `azure.animator`。选中节点没有动画器时，使用首个绑定。
点击 **Open…**，从列表选择场景控制器或工程动画图，再点 **Open**。
**Browse…** 可浏览挂载目录中的 `.azureanim` 和 `.json` 文件。路径只读。
**Folder…** 指定新建和导出的文件夹，默认使用工程资源目录。
**New Controller** 将 `Motion.azureanim` 写入磁盘并打开。
**Export Copy** 生成供通用动画器使用的 `Motion.json`，副本独立于原图的运行时配对，原图与保存点保持不变。
同名文件自动加上 `-2`、`-3` 等序号。

编辑器直接读写[动画图](../../../docs/runtime/animation-graph.md)的 v6 和 v7 格式。
独立资产按片段编号编辑。绑定模型后，面板读取片段名、关节和骨骼路径，并校验片段与遮罩。
动画器组件指定的起始状态优先于图的默认入口。更名或删除被引用的起始状态前，先修改该组件。

## 编辑与预览

- 绑定条下方的工具栏提供 **Play / Pause**、**Step**、**Reset** 与 **Layers**。
  在 **Layers** 中切换图层或点击 **Add Layer**。窄面板将放不下的操作收进 **•••**。
- 点击 **••• > Expand** 展开工作区，点击 **••• > Dock** 返回停靠面板。
  左栏选择层、添加参数与状态，中间查看连接，右栏按名称和值两列编辑属性。
- 基础层提供完整姿势。可在其上添加最多七层，按序调整权重、Override 或 Additive 模式及遮罩。
  遮罩为空时使用全身。绑定模型后从下拉列表选择骨骼，点击 **Add to Mask**，逐条设置局部权重。
  已加入的骨骼路径只读。更换时先移除旧项。
- 状态名使用 `组名/状态名` 可在画布形成子状态分组。选中状态后调整片段、预览速度和循环。
  名称编辑使用回车确认。可从 Entry 拖到状态输入端口指定默认入口。
- 右键点击画布空白处，选择 **Create State > Empty State**，在点击位置添加并选中新状态。
  右键点击状态，选择 **Set as Layer Default State** 设置默认状态。
  **Delete State** 删除当前状态。按 **Delete** 可批量删除选中的状态和关联过渡。
  Entry 和 Any State 受保护，每层至少保留一个状态。
- 参数支持 Boolean、Integer、Float、Trigger。点击参数名编辑定义，旁边的控件向预览送入值。
  先选首个条件，再从输出端口拖到另一状态的输入端口创建过渡。
  端口由状态机生成。选中连线可调比较符、阈值、匹配方式、混合秒数和退出秒数。
  右键点线、选线按 Delete 或按 Alt 点击端口可断开过渡。Entry 始终保留一个默认目标。
- Any State 对当前层除目标自身外的所有状态生效。保存时展开为原生条件边。
  同组边用 `editorAnyState` 标记，增删状态时同步来源。没有标记的原生边保留原有顺序。
  编辑器检查展开后的过渡，阻止新连线形成环路。
- 左键框选后拖动任一选中节点即可移动整组。中键或右键拖动平移，滚轮围绕指针缩放。
  双击节点聚焦，按 **F** 或在空白处右键选择 **Frame All** 显示全图。各层的手动布局保存在当前编辑会话中。
- 点击工具栏的 **Play** 后，琥珀色边框跟踪当前状态。下方进度线和顶部读数显示混合进度。
  预览采用原生状态机和骨骼采样，在左栏显示关节位置，并丢弃脚本事件。单帧步长为 1/60 秒。
  `editorPlaybackRate` 按状态保存图内试播倍率，独立 Player 沿用运行时动画器的播放速率。
- 编辑器 Play 期间面板只读，观察已绑定场景对象的动画器与实际采样权重。
  混合空间按目标片段集累计权重。多个状态共用同一组采样时，呈现接口无法区分已合并的来源。

## 编辑命令

`animator.create(destination)` 在挂载目录创建控制器并返回资产标识。
传入所选物体的 `node` 可同步挂载。已有控制器用 `animator.open(asset)` 打开，
或用 `animator.open(node)` 打开场景绑定。`animator.attach(node, revision)` 要求当前控制器已保存且未绑定。

`animator.state.add` 的可选参数 `position` 使用画布逻辑坐标 `[x, y]`。
`animator.state.remove-many` 的 `indices` 使用所属层内从零开始的状态索引，排除 Entry 和 Any State。
批量操作须传入 `animator.describe` 返回的当前 `revision`。索引重复、越界或版本过期时整批拒绝。

## 写回与历史

编辑通过 `EditRegistry` 进入当前场景文档的撤销与重做历史。连续拖动合并成一次操作。
创建与布局、批量删除分别支持一步撤销。撤销组件挂载后，项目仍保留控制器资产。
动画图单独保存。关闭工程或场景前请先点击图上的 **Save**。
打开其他图前须保存当前修改，或在 **••• > Reload** 中明确放弃。
**••• > Undo** 与 **••• > Redo** 操作当前文档的历史。切换图时只移除原动画图的历史。

未编辑的保存保留原始字节。修改后以原始有序 JSON 为基础应用差异，核对解析结果后同卷替换。
事件轨道、形变通道、可见性表及扩展字段保留。文件在外部变化时停止写入。

[原生测试](../../../tests/animator_graph/AnimatorGraphTests.cpp)覆盖编辑与持久化。
[窗口验收](../../../tests/plugins/animator_window.py)使用合成单关节五层夹具。
[资产与菜单回放](../../../tests/plugins/animator_material_graph_window.py)验证创建、自动挂载、Inspector 跳转和画布输入。
在调度器中传入 `--executable` 指定 Release 宿主，`--output` 指向新的受管子目录。
