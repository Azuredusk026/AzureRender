# 材质节点图与渲染视口工具

将 `AzureMaterialGraphEditor` 追加到构建缓存 `AZURE_EDITOR_PLUGINS`，重新配置并构建 `AzureRender`。
在工程清单 `plugins` 数组中加入 `"material-graph"`。与[粒子编辑器](../vfx_editor/README.md)共用时保留两项。
打开关卡，从 **Window > Rendering > Shader Graph** 进入面板。
使用绑定条下方的 **Graph | Cameras** 切换工作区。
**Fit** 显示全图，右端的 **•••** 菜单提供节点、资产和历史操作。
点击 **••• > Expand** 展开，点击 **••• > Dock** 返回停靠面板。

## 创建、打开和绑定

1. 在 **Assets > Create > Shader Graph** 中创建图源。
   编辑器在所选目录生成 `.azmatgraph` 和可绑定的 `.azurematerial`。
   双击 **Project** 中的图源即可打开。
2. 空面板的 **Create Shader Graph** 会创建并打开图源。
   **Open Existing…** 列出工程内的图源。
   **••• > New Shader Graph** 默认使用 `Graph.azmatgraph`，同名时自动追加序号。
   使用 **••• > Folder…** 指定挂载目录内的文件夹。
   使用 **••• > Open…** 在列表中选择已有图源并打开。
3. 顶栏显示图源路径和使用该材质的场景模型。点击模型名即可选中它。
   新建图源时，资产索引同时登记图源和关联材质。首次打开即可定位输出。
   **Ping** 在 **Project** 中定位图源。
   选中网格，在材质预览旁选择材质槽，点击 **Assign** 绑定材质，随后保存关卡。
4. 停止编辑后自动编译，绑定条的 **Save** 立即写入。
   预览球和主视口随有效修改更新。
   图源、材质或片段着色器发生外部修改时，保存会中止。
   在 Windows 上，允许替换文件的读取方可以继续查看旧版本。
   编辑器核对图源或片段着色器的原件和候选内容，原子替换后，新读者可见已保存的内容。
   遇到写入方或禁止替换的读取方时，编辑器会重试。
   等待间隔逐次增长，最多等待 7 次，计划等待时间合计 348 毫秒。
   每次等待后重新比对临时文件和目标文件。持续占用或内容变化时保留磁盘原件并报告保存失败。

## 节点操作与保存

右键点击空白处，在 **Create Node...** 中按名称或类型搜索。
选择结果即在右键落点插入并选中节点。**••• > Add Node…** 使用自动布局。
选中节点后，在 **Node Properties** 按名称和值两列编辑参数。
从项目图像列表选择纹理。已接线的输入显示来源节点编号。
选中主输出可切换着色模型，并保留基础色连线。

右键普通节点可选 **Duplicate**、**Disconnect All** 或 **Delete**。
复制保留节点参数。**Delete** 键支持删除框选的多个节点，并保留主输出。
从输出拖到同类型输入即可连接，靠近输入时自动吸附。
右键点击连线、选线按 **Delete** 或按住 **Alt** 点击端口可断线。

使用 **••• > Undo** 和 **••• > Redo** 恢复节点、布局、连线和参数。
批量删除和断线各记一次操作。拖动参数合并为一次修改。
环路和类型冲突会保留当前图和画面。
在诊断中按 `material-graph` 查询 `Cycle`、`TypeMismatch`。

| 节点 | 用法 |
| --- | --- |
| `Constant`、`Scalar`、`Math` | 线性 RGB、标量、加减乘除及最小值和最大值。除数接近零时返回零 |
| `UVScale`、`UVScroll`、`Texture` | 缩放和偏移、每秒位移、重复采样工程图像。空 UV 输入使用网格 UV |
| `Fresnel`、`Mix` | 根据法线和视线计算边缘权重，接至 `t` 在两种颜色间线性插值 |
| `PBR`、`StylizedToon` | 基础色可随像素变化。粗糙度、金属度、阴影分界及柔化宽度使用恒定标量 |

每图最多 64 个节点、128 条连线、4 张输入图像。每张图像上限 32 MiB，长宽各不超过 8192 像素。
图源的 `.azmeta` 通过 UUID 关联标准材质。
保留图源、材质、`Generated/MaterialGraphs/` 下的贴图及对应 `.azmeta`。
工程根目录 `MaterialGraphs/` 按材质 UUID 保存 GLSL 450 `.frag`。
同目录的既有 `.azmatgraph` 可按对应材质打开。

图布局由 `AzureUi::NodeGraphCanvas` 自动生成，支持左键框选和多节点拖动。
中键或右键拖动平移，滚轮围绕指针缩放。双击聚焦。
按 **F** 或在空白处右键选择 **Frame All** 显示全图。
手动布局保存在当前编辑会话中。

## 编辑命令

`mg.create(destination)` 返回新图源的 `asset` 标识，并保留当前编辑会话。
`mg.open(asset)` 接受图源或对应材质的 UUID 和工程路径。
`mg.describe` 通过 `sourceAsset`、`sourcePath` 提供编辑入口。
`asset`、`path` 指向用于绑定和预览的标准材质。

`mg.add` 可附带 `position: [x, y]`，坐标使用画布逻辑像素。
`mg.remove-many` 接收节点编号数组 `nodes` 和当前 `revision`。
过期版本、重复编号和包含主输出的删除请求均整体拒绝。

## 动态预览

标准材质使用原生 `azure.pbr` 或带 `stylizedToon` 的 `azure.profile`。
普通启动和独立 Player 使用时间为零、视线正对表面的 128 × 128 参考贴图。
启用动态预览时，从引擎目录生成工程专用热重载配置，再用同一工程启动编辑器。

```powershell
$project = 'D:/MyProject/project.azureproject'
$profile = python -B src/plugins/material_graph/prepare_reload.py --project $project
if ($LASTEXITCODE -eq 0) {
    & build/ninja-msvc-release/AzureRender.exe --editor-project $project --shader-reload $profile
}
```

默认读取 `build/ninja-msvc-release/shader-reload.json`。其他构建目录可传 `--catalog`。
私有网格着色器位于工程 `.azure/material-graph/`。编辑器使用原生后台编译服务替换常规网格片段程序。
每张输入图像占一块 128 × 128 图块。相同表达式结构共享程序，调参只更新材质和图集。
首次编译或更改连线结构可能需要等待管线创建。工程重开时从校验通过的图源恢复，最多 16 个动态材质。
编辑时场景时钟静止。打开顶部 **Play** 下拉菜单，选择 **Simulate** 查看 UV 流动。暂停可检查当前帧，停止后继续编辑。

## 视口工具

- 选择局部 `azure.post-process`。蓝线表示世界坐标下的盒体或球体，橙线表示混合距离。
  拖动蓝点改变半尺寸或半径，拖动橙点改变衰减距离。松手提交一次，Esc 取消。全局体积没有边界。
  在 **Cameras** 中使用 **••• > Save Scene** 保存场景与体积变更。
- 相机栈按 `CameraRegistry` 解析的优先级和依赖顺序列出活动相机。
  点击 **Preview** 单独检查任一层。
  **Preview Stack** 在左上角叠加 Base 与 Overlay，可调预览不透明度。
  TargetTexture 单独查看。

  该预览使用 480 × 270 离屏视图和相机调色，最多同时占用三个共享视图。
  使用 **View in Scene** 核对精确镜头构图。
  合成透明度仅用于检查画面。运行时的目标贴图绑定和相机输出由工程决定。

## 验证

Release 目标包括 `AzureMaterialGraphEditorTests`、`AzureRender`、`AzureEditorBare` 和 `AzurePlayer`。
通过仓库调度器运行 [AzureEditor.MaterialGraph](../../../tests/material_graph/MaterialGraphTests.cpp) 和
[窗口回放](../../../tests/material_graph/test_window.py)。每次用 `--output` 指向新的受管子目录。
`--part` 取 `graph`、`views`、`shader` 或 `bare`。视口回放同时启用粒子编辑器。

[资产与菜单回放](../../../tests/plugins/animator_material_graph_window.py)同时启用 Animator 和 Shader Graph。
该回放验证空面板创建、资产双击、节点搜索、复制、断线和删除。
