# Story Graph 与 Story Director 验收

[操作说明](../../src/plugins/narrative/README.md)列出资产格式、入口与播放方式。
测试使用工程副本。空工程夹具在 `empty-3d` 的清单中启用 `narrative`。
测试结束后，原始示例和用户工程保持原状。

## 原生契约

[StoryDirectorTests.cpp](StoryDirectorTests.cpp) 使用真实的组件注册表和编辑器会话。
Release 目标为 `AzureStoryDirectorTests`，CTest 名称为 `AzureNarrative.StoryDirector`。

| 操作 | 验收条件 |
| --- | --- |
| 创建资产 | 数据表可解析，入口属于首章首场。引用可按资产标识解析到磁盘文件 |
| 指定保存路径 | 接受工程资产目录。拒绝越界、重名和错误后缀 |
| 缺失工厂 | 原生测试核对缺失插件的名称和错误。精简版窗口回放验证载入失败后仍保留原工程和可用命令 |
| 挂载导演 | 支持创建空物体或指定场景物体。撤销保留独立文件，重做恢复全部字段 |
| 编辑与保存 | 编辑前后核对磁盘内容。断线草稿可回退，批量删除清除连线与布局 |
| 切换来源 | Inspector 跟随组件，Project 可固定另一份文件。改绑时保留未保存内容，保存和还原后重新跟随 |
| 外部修改 | 保存冲突保留双方内容。显式重读恢复磁盘文件 |
| Play | 检查入口覆盖、禁用、关闭自动播放、显式预览、等待动作和分支选择。Simulate 保持静默 |

## 窗口回放

[窗口测试](../python/test_story_director.py) 使用编辑器输入端点回放鼠标和键盘。
Windows 构建链接 `AzureNarrativeEditor` 时注册 `AzureEditor.StoryDirectorGpu`。
该测试串行启动三个窗口会话。直接运行脚本时可通过 `--output` 指定新的证据目录。

1. 从 **Window > Narrative > Story Graph** 打开空面板。
   点击主按钮，核对文件、章节、物体、组件和首次建图提示。另建资产后往返 Project 和 Inspector。
2. 验证 **Ping** 与绑定物体定位。右键点击空白处，搜索并创建三种节点。
   将弹出点反投影到画布后，与节点坐标和屏幕标题位置逐项比对。
   比较资产栏、工具栏、画布及 **+ Node** 的实际坐标。工具栏高度为 28 个逻辑像素，控件同排且互不重叠。
   逐项测量 **Speaker**、**Dialogue**、**Duration**、**Branches** 的标签位置和右列边界。
   展开 **•••** 核对菜单分组顺序，在时间轴拖动播放位置、预览与归零。
   检查 **Play** 和 **+ Node** 的下拉菜单与触发按钮对齐，保持相邻搜索框可见。
   通过 **+ Node** 新增对话后核对选中项，单次撤销应同步还原节点、位置与保存状态。新增分支后检查草稿并放弃。
3. 检查入口、复制、右键删除、Delete、F、连线、断开和草稿放弃。
   删除节点后核对场景物体数量。保存后从选中节点播放。
4. 重新打开工程，核对绑定与布局。直接从图窗口进入 Play，点击下一句和结束。
   切换 `editor.language`，核对窗口标题、溢出菜单、右键菜单和绑定。将界面缩放设为 200%，在节点属性弹窗修改对白并还原。
5. 将独立文件和索引元数据复制到另一份空工程。
   从空面板选择已有资产，挂载到场景。预览尚未保存的分支并检查源文件。
   新建空物体，挂载第二份故事后撤销，检查两个物体及两份文件。
   在 Inspector 用 **Add Component** 手动添加导演，选择第二份文件，点击 **Open in Story Graph** 核对绑定。

输入端点覆盖编辑器事件和实际窗口绘制。实体键鼠操作需要单独记录。
测试还检查 `uiErrors`、标准输出及错误日志中的 ImGui 断言。

## 兼容性

- `AzureNarrative.*` 覆盖指令、文档、舞台、玩法和运行时。
  `AzureNarrative.Authoring` 在已有工程级剧情中创建独立导演，撤销后核对原始指令表和数据文件。
- `AzureEditor.StoryDocument`、`AzureEditor.StoryAuthoring` 和 Visual Novel 回放覆盖原有工程数据表。
- `test_story_graph.py`、`test_story_choices.py`、`test_story_variables.py` 和 `test_story_cast.py` 使用 `after-rain` 副本。
- `test_story_layout.py` 验证同屏舞台和剧情工具。舞台、演员及热重载测试通过窗口菜单打开面板。
- `test_narrative_stages.py` 和 `test_narrative_gameplay.py` 验证舞台切换与跨脚本后端存档。
- `test_story_source_reload.py` 通过 `--install` 指定安装目录。精简安装可另传 `--source examples/visual-novel`。
  文件替换会触发 Project 重建索引。测试核对热重载时的图层资源复用，以及关闭监听后画面与版本保持稳定。

共享构建、CTest 和窗口回放依照[协作与验收](../../docs/development-workflow.md)排队。
模块边界脚本接收 `--source . --build-dir build/ninja-msvc-release`。

## Windows Release 验收记录

2027 年 1 月 2 日在 Windows x64 和 GeForce RTX 4060 Laptop GPU 上执行。
本机记录位于 `build/runs/20270101-221530-wave2a-story-director-37e46e/`。
`acceptance.json` 汇总提交、程序摘要和各项检查，`dispatch.json` 保留调度结果。
调度编号用于查询本机记录。最终验收包含构建、安装、一次 CTest 和 30 组独立回放。
窗口回放使用编辑器输入端点。Release 窗口未开启 Vulkan 验证层，未测试实体键鼠或其他设备。

| 范围 | 结果 | 本机证据 |
| --- | --- | --- |
| 增量构建与安装 | 22 个目标通过，安装版与构建版程序摘要一致 | 18716、18720 |
| 原生与 GPU 回归 | 27 项通过，失败和跳过均为 0 | 18725，`story-final.xml` |
| 安装版 Story Graph | 空工程、绑定入口、三类节点、右键与键盘、保存重开、播放及 200% 缩放通过 | 18721，`installed-director/summary.json` |
| 旧工程创作 | 章节、命令、选项、变量、演员、舞台预览与插件切换通过，覆盖大列表和实例重开 | `final-graph/graph.json`、`final-commands/commands.json` 等 |
| 舞台切换 | 编辑器和 Player 的 8 组检查通过，包含平面、空间、预设、跨标签页编辑和存档恢复 | `final-editor-*/stages.json`、`final-player-*/stages.json` |
| 舞台布局 | 构建版与安装版各完成 8 次拖动和 35 次点击，保存文件摘要相同 | 18723、18728 |
| 工程级热加载 | 复用图层绑定两次。无效数据、纹理绑定冲突、关闭监听与手动恢复的对照画面差异均为 0 像素 | 18724，`installed-reload2/reload.json` |
| Lua 与 CoreCLR | 各后端单独运行及双向切换均通过。每种路径检查 3 个 Player 进程、6 个存档和 11 帧画面 | 18717、18722、18726、18730 |
| 模块边界 | 源码检查与 7 个宿主的编译依赖检查均为 0 项违规 | `boundaries-final.json`、`boundaries-final-ninja.json` |

### 回归处理

- 一次布局回放未找到 `viewport.image`，收集截图时等待帧超时。未能确定触发条件。两次原样复测均通过。
- 旧工程的时间轴写入会触发资产索引刷新。窗口测试在刷新完成后执行下一次带版本的编辑。
- 目录扫描曾绕过剧情监听，导致图层复用检查失败。同一绑定改由剧情监听接收新内容，关闭监听后再核对完整索引刷新。
- 跨后端复测使用 .NET 9 SDK 和工程要求的 9.0.22 运行时。并行提交曾改变程序集中的源版本信息。
  两次编译在相同仓库版本下完成后，再比较程序集、存档和画面。

## 舞台与时间轴

`AzureEditor.StoryLayoutGpu` 通过[布局回放](../python/test_story_layout.py)在默认工作区中打开分层工程、切换到 **UI Layout**。
同屏显示舞台和编辑面板后，检查查找表路径及维度。
脚本检查编辑区与 **Scene** 同时可见，逐项选择界面元素，拖动控制点并核对跨撤销和重做的像素一致性。
切回 **Graph** 时核对原停靠区域。

[分层窗口入口](layered_window.py)使用 Visual Novel 示例的原始测试场景、输入、逐帧断言和重开检查。
它补充 **Window > Narrative > Story Graph** 和 **Window > Layouts > Render Workbench** 的菜单导航。
热点测试首先确认画布拒绝新增会形成回路的连接。
在测试副本中按 **Alt** 点击 `quiet` 的输出，断开通往 `pan` 的返回线，保留原有热点并记录手势检查的初始内容。
绘制或复制热点时，先检查未连接的矩形仍为草稿，再回到 Graph 拖动输出端口连接目标。
连线生效后比较文件、手柄位置与重开结果。撤销连线后可在菜单中放弃草稿。
撤销与重做前等待 Project 完成文件索引刷新，每条历史命令只执行一次。
在引擎目录通过调度器运行。每次运行使用新的输出目录。

```powershell
python -B -X utf8 tests/narrative/layered_window.py --executable build/ninja-msvc-release/AzureRender.exe --case timeline --dpi 1.25 --output "$run/timeline"
python -B -X utf8 tests/narrative/layered_window.py --executable build/ninja-msvc-release/AzureRender.exe --case hotspots --dpi 1.25 --output "$run/hotspots"
python -B -X utf8 tests/narrative/layered_window.py --executable build/ninja-msvc-release/AzureRender.exe --case workbench --output "$run/workbench"
```

`timeline` 与 `hotspots` 还需按 100% 缩放分别检查，省略 `--dpi` 即可。

## 分层工程画面回放

`AzureEditor.VisualNovelGpu` 使用 [Visual Novel 回放](../../examples/visual-novel/tests/test_replay.py)检查分层场景和播放结束后的像素一致性。
CTest 为这项回放指定 **Render Workbench** 布局。单独运行示例脚本时，将进程环境变量 `AZURERENDER_EDITOR_WORKSPACE` 设为 `workbench`，
将 `AZURERENDER_EDITOR_UI_ACTIONS` 设为[工作台输入文件](visual_novel_workbench.json)的绝对路径。
这两个变量仅对该次回放生效。输入在第 3 帧打开 Render Graph 标签页，第 7 帧关闭动态计时叠层，第 10 帧将鼠标移出按钮。
保留 GPU 计时采集、查找表维度、视口像素和停止恢复检查。验收记录注明所用布局。
