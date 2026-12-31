# 材质节点图与渲染视口工具

将 `AzureMaterialGraphEditor` 追加到构建缓存 `AZURE_EDITOR_PLUGINS`，重新配置并构建 `AzureRender`。
在工程清单 `plugins` 数组中加入 `"material-graph"`。与[粒子编辑器](../vfx_editor/README.md)共用时保留两项。
打开关卡，在 **Material Graph** 面板切换“材质图”和“相机栈”。
点击“展开”使用完整工作区，点击“还原”返回停靠面板。

## 创作与保存

1. “新建”在工程资源目录生成 `Graph.azurematerial`。同名文件自动追加序号。
   可通过“选择目录…”指定工程挂载目录内的文件夹。
   打开已有图时，从只读列表选择带图源和着色器的图材质，再点击“打开”。
2. 选中网格，选择材质槽，点击“绑定材质”。右侧预览球和主视口会随有效编辑更新。绑定后保存关卡。
3. 点击“+ 节点”。由节点类型生成只读端口，从输出拖到同类型输入即可连接。
   连线靠近输入时自动吸附。右键点线、选线按 Delete 或按 Alt 点击端口可断线。
   选中节点编辑参数。纹理从工程图像列表选择。选中输出节点可切换着色模型，保留基础色连线。
4. 使用撤销、重做还原节点、连线和参数。拖动参数合并为一次修改。停下编辑后自动编译，“应用”立即写入。
   环路和类型冲突会保留当前图和画面，可在诊断中按 `material-graph` 查询 `Cycle`、`TypeMismatch`。

| 节点 | 用法 |
| --- | --- |
| `Constant`、`Scalar`、`Math` | 线性 RGB、标量、加减乘除及最小值和最大值。除数接近零时返回零 |
| `UVScale`、`UVScroll`、`Texture` | 缩放和偏移、每秒位移、重复采样工程图像。空 UV 输入使用网格 UV |
| `Fresnel`、`Mix` | 根据法线和视线计算边缘权重，接至 `t` 在两种颜色间线性插值 |
| `PBR`、`StylizedToon` | 基础色可随像素变化。粗糙度、金属度、阴影分界及柔化宽度使用恒定标量 |

每图最多 64 个节点、128 条连线、4 张输入图像。每张图像上限 32 MiB，长宽各不超过 8192 像素。
保留标准材质、`Generated/MaterialGraphs/` 下的贴图及对应 `.azmeta`。
工程根目录 `MaterialGraphs/` 按材质 UUID 保存完整 `.azmatgraph` 和计算线性基础色的 GLSL 450 `.frag`。
图布局由 `AzureUi::NodeGraphCanvas` 自动生成，支持左键框选和多节点拖动。
中键或右键拖动平移，滚轮围绕指针缩放。双击聚焦，按 F 显示全图。
手动布局保存在当前编辑会话中。材质写入前会检查外部修改。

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
编辑时场景时钟静止。点击顶部“模拟”查看 UV 流动，暂停检查当前帧，停止后继续编辑。

## 视口工具

- 选择局部 `azure.post-process`。蓝线表示世界坐标下的盒体或球体，橙线表示混合距离。
  拖动蓝点改变半尺寸或半径，拖动橙点改变衰减距离。松手提交一次，Esc 取消。全局体积没有边界。
- 相机栈按 `CameraRegistry` 解析的优先级和依赖顺序列出活动相机。点击“查看”单独检查任一层。
  “合成预览”在左上角叠加 Base 与 Overlay，可调预览不透明度。TargetTexture 单独查看。
  该预览使用 480 × 270 离屏视图和相机调色，最多同时占用三个共享视图。精确镜头构图用“主视口”核对。
  合成透明度仅用于检查画面。运行时的目标贴图绑定和相机输出由工程决定。

## 验证

Release 目标包括 `AzureMaterialGraphEditorTests`、`AzureRender`、`AzureEditorBare` 和 `AzurePlayer`。
通过仓库调度器运行 [AzureEditor.MaterialGraph](../../../tests/material_graph/MaterialGraphTests.cpp) 和
[窗口回放](../../../tests/material_graph/test_window.py)。每次用 `--output` 指向新的受管子目录。
`--part` 取 `graph`、`views`、`shader` 或 `bare`。视口回放同时启用粒子编辑器。
