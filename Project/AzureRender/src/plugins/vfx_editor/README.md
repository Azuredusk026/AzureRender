# Particle System 粒子编辑器

将 `AzureVfxEditor` 追加到构建缓存 `AZURE_EDITOR_PLUGINS`，重新配置并构建 `AzureRender`。
在工程清单的 `plugins` 数组中加入 `"vfx-editor"`。打开工程关卡，选择 **Window > Effects > Particle System**。

## 编辑和保存

1. 点击 **Create Particle System**，创建带粒子池和发射器的物体并开始预览。
   也可单选一个物体，点击 **Attach to Selected Object**。独立的空物体会获得默认粒子池，已有[网格粒子](../../../docs/runtime/mesh-particles.md)模型需通过刚性关节和独立根节点校验。无法挂载时，将指针停在按钮上查看原因。
   已有发射器可从 Inspector 的 **Open in Particle System** 打开。
   **Select Particle System…** 列出当前场景的发射器。
   已绑定时，从 **•••** 菜单新建或切换发射器。
2. 属性页左列显示字段名，右列提供编辑控件。
   在 **Emission** 调整盒体范围、方向、初速和重力。
   **Shape** 在盒形和球形间切换。零方向使用球形发射。
   蓝线标出出生范围。橙色箭头和球环表示初速方向。
   球环半径取最高初速乘以一秒内的寿命，显示范围为 0.25 至 1000。
   视口菜单可选择显示全部、选中项或隐藏辅助线。
3. 绑定栏下方的单行播放条提供播放、暂停、单步、重置和时间定位。
   单步间隔为 1/60 秒。拖动时间条会暂停预览。
   面板变窄时，放不下的控件移入右侧 **•••** 菜单。
   选择 **Use Scene Time** 释放预览时钟。
   每秒发射量为零时可在 **Timing** 设置批次。
4. 在 **Lifetime** 中拖动尺寸控制点。选中控制点后可编辑 RGBA、插入或删除关键帧。
   首尾时间固定为 0 和 1。渐大、缩小、淡入和淡出使用组件的连续包络。
5. 在 **Pool** 选择面片或八面体，设置槽数和每槽帧数。
   **Capacity** 指定同时存在的粒子数上限。
   图集填写工程内 PNG 或 JPEG 的资产标识或挂载路径。
   指定列数和行数后点击 **Apply Pool**。
6. 顶部显示粒子池和绑定的场景物体。单击物体定位节点。
   **Ping** 定位项目内的粒子池，外部模型可定位其场景物体。
   **•••** 菜单中的 **Undo** 和 **Redo** 使用场景历史。
   星号表示场景有未保存的改动，**Save** 保存关卡。

## 数据与生命周期

发射器沿用 `azure.particle-emitter` 版本 1。已有模型保留原网格、材质和图块。
插件生成的池在 glTF 的 `asset.extras.azureParticlePool` 中保存版本 1 的原始曲线。
2 至 16 个关键帧按时间线性插值，写入各帧的顶点尺寸和颜色。
每槽 1 至 64 帧，单帧使用首键。默认 8 帧对应一个寿命周期。
调整图集周期会同步重复帧颜色和形状。图块按从左到右、从上到下的顺序播放。
各图块占相同帧数，整个池至多有 4096 个刚性根。贴图上限为 12 MiB。

生成器按内容复用项目内的 `Generated/Particles/` 资产。曲线拖动结束时发布一个版本。
场景历史切换资源引用。已有版本留给共享节点和历史记录使用。
提交项目时同时保留 glTF 和对应的 `.azmeta`。
Play 和独立 Player 直接读取原生池。各场景标签单独持有预览时钟。
编辑器主线程通过 `ISceneViewSource` 提供临时快照。切换选中节点时释放该时钟。
仅启用粒子预览时，Particle System 默认与右侧 Inspector 共用停靠区。创建或挂载后，Scene 视图显示实时预览。
多个预览提供者同时启用时，在 **•••** 菜单的 **Scene Preview** 分组切换。
粒子预览操作会选中 Particle System，切换到其他预览时保留当前进度。
切换工程时，宿主释放文档服务、视口提供者和面板。

## 操作与验证

| 操作 | 参数 |
| --- | --- |
| `vfx.open` | 传 `node`，选择带 `azure.particle-emitter` 的物体 |
| `vfx.create`、`vfx.attach` | 新建可传 `id` 和 `pool`。挂载可传 `node` 和初始 `fields` |
| `vfx.patch`、`vfx.pool` | 传组件 `fields` 或完整 `pool`。可传 `node`，池替换可附原 `resource` |
| `vfx.preview` | `action` 取 `play`、`pause`、`reset`、`step`、`seek` 或 `release`。定位传 `seconds` |
| `vfx.describe` | 查询挂载条件、选择、组件、粒子池资产、场景保存状态、独立时钟及全细节下的存活数量 |

Release 构建目标为 `AzureVfxEditorTests`、`AzureRender`、`AzureEditorBare` 和 `AzurePlayer`。
[原生测试](../../../tests/vfx_editor/VfxEditorTests.cpp)注册为 `AzureEditor.VfxEditor`。
[窗口回放](../../../tests/vfx_editor/test_window.py)使用 `--output` 指向新的受管子目录。
窗口回放核对播放条位置、菜单操作、四个属性页的列对齐和场景像素。
加上 `--bare` 验证空目录宿主。CTest 和窗口进程均通过仓库调度器执行。
