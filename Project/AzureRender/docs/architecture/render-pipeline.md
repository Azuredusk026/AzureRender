# 渲染管线与可执行功能

## 选择和实例

`RenderPipelineSelection` 使用字符串选择渲染管线和功能。
`createRenderPipeline` 为每个打开的视图独立创建实例。
渲染器和功能沿用 `ExtensionRegistry` 的版本与依赖检查。
功能选择应显式包含所需依赖，实例按注册依赖顺序挂载。

内置入口由 `BuiltinRendererCatalog::createRegistry` 提供。
旧场景类型、字符串标识和文档选择沿用当前映射。
旧渲染器的声明、资源释放和逐帧提交通知由适配层转发。

## 逻辑设备与后端

[设备创建](../../src/app/AzureRenderDevice.cpp)按硬件支持和配置选择功能。
`vkCreateDevice` 成功后，宿主保留实际提交的基础功能表。
[后端选项](../../src/rhi/VulkanRhi.hpp)传递该表、扩展功能、检查接口和缓存状态。
仅凭物理设备的支持列表，无法判断当前逻辑设备有哪些可用功能。

[Vulkan 后端](../../src/rhi/VulkanRhi.cpp)在建立时读取设备上限。
采样器按上限约束 LOD 偏移和各向异性倍率。
片元存储缓冲区同时受字节范围、单阶段描述符数和集合描述符数限制。
格式支持仍按请求的格式和用途检查。

管线缓存和检查接口归宿主持有，生命周期覆盖后端。
缓存句柄有效且载入字节数确认为零时，创建过程采用冷启动策略。
[无设备回归](../../tests/VulkanDeviceOptionsTests.cpp)覆盖功能开关、固定上限与缓存状态。

## 物体阴影与参考视图

[阴影上传](../../src/render/ShadowTileBounds.hpp)在写入前检查映射状态与页数。
同一缓冲区依次存放深度边界、对齐填充、记录头和物体记录。
上传时按图集页序直接写入每页的 GPU 参数，保留前面的深度数据。
页数减少时清零未使用的尾部，越界请求保持原内容。

[参考深度与可见性](../../src/scenes/mesh/SurfaceSnapshot.cpp)按帧槽声明深度、法线与物体标识附件。
物体阴影就绪时，`ReferenceVisibility` 将物体标识资源和可见性通道成对传给主表面，声明采样用途与执行依赖。
只输出深度的视图省去这组依赖。
布局与失败处理见[阴影测试](../../tests/ObjectShadowAtlasTests.cpp)和[参考相机测试](../../tests/ReferenceCameraViewTests.cpp)。

## 视图生命周期

管线在渲染器就绪后挂载所选功能。
增量加载沿用渲染器的预算和就绪结果。
挂载失败时，管线先清理当前功能，再逆序释放已挂载项。
功能应支持在部分挂载完成时执行 `detach`。

每帧先更新渲染器，再调用已挂载功能的 `prepare`。
功能通过 `declarePasses` 声明资源用途和命令回调。
`RenderFeatureStage` 选择功能参与的阶段。
[事件表](../../src/extensions/RenderFeatureStage.hpp)给出各阶段的默认声明位置。
功能通过 `passEvent(phase)` 单独指定每个阶段的插入位置。
例如在 `BeforeShadows` 声明遮挡数据，在 `AfterGbuffer` 读取颜色。

同一事件按阶段与注册顺序声明，场景先于同阶段的默认功能。
黑板共享声明结果，读取句柄的通道仍须声明实际资源用途。
图编译器根据读写冲突和显式依赖决定执行顺序。
多个通道同时就绪时，优先执行声明编号较小的通道。

[调度用例](../../tests/render/RenderPassEventTests.cpp)遍历四个通道间的 4,096 种无自环依赖图。
[参考计算](../../tests/support/FourNodeOrders.hpp)对每张图枚举全部 24 种排列。
可执行时核对声明顺序与 NullRhi 录制顺序。有环时检查执行表为空。

[事件调度](../../src/extensions/RenderFeatureSchedule.cpp)统一计算场景功能的声明顺序。
[视图渲染器](../../src/render/ViewRenderer.cpp)在当前图内发布附件和解析结果。
[屏幕功能](../../src/render/features/screen_effects/ScreenFeatures.cpp)通过同一块黑板消费当前视图的资源。

跨阶段独立工作可以同时就绪，事件本身不产生依赖边。
需要保留外部副作用的通道调用 `markSideEffect`。
外部顺序约束可用 `dependsOn` 表达，图编译器会拒绝环。
[空设备测试](../../tests/render/RenderPassEventTests.cpp)核对独立通道、反向依赖和输出裁剪。

视图尺寸变化由 `resize` 通知。
宿主应在命令录制结束和设备提交退休以后关闭视图。
带功能的管线通过重新加载应用场景级资源变化。
空功能选择沿用渲染器现有的场景复用判断。

## 全屏绘制与着色器所有权

[FullscreenTriangle](../../src/render/FullscreenTriangle.cpp) 为一批同步管线持有顶点模块。
`target` 默认关闭深度读写、剔除和混合，写入一个颜色附件。
调用方选择布局、渲染通道和附件数量，按需配置深度比较、混合与写入掩码。
返回的管线由调用方销毁。

时域重建的复制和解析共用顶点模块。
黑洞的追踪、时域过滤和合成在加载或重建时共用一份顶点模块。
路径追踪和多重采样解析各自保留深度比较规则。
屏幕效果由输入类型决定是否混合。

[ScopedShaderModule](../../src/rhi/ScopedShaderModule.hpp) 从字节码创建临时模块。
模块可移动，作用域退出时释放一次。
`get()` 返回借用句柄，创建管线的任务须在模块释放前结束。
材质缓存持有的模块由对应缓存回收。

### 视图显示管线

[ViewRenderer](../../src/render/ViewRenderer.cpp) 统一声明窗口和离屏相机的视图附件、场景、解析与输出。
[显示特性](../../src/render/features/screen_effects/DisplayFeatures.cpp)持有描述符布局、帧槽绑定和 [DisplayPipelines](../../src/render/features/screen_effects/DisplayPipelines.cpp)。
一个输出版本的提交全部完成后，视图按注册的反序释放特性，再释放渲染通道与附件。
RHI 统一管理管线缓存、创建反馈和功能检查。
着色器模块在创建期间临时持有，任何一步失败都回收此前取得的资源。

| 用途 | 目标与输入 | 混合 |
| --- | --- | --- |
| 调色与内轮廓 | 普通视图写入空间抗锯齿的输入，展示模式写入输出通道 | 关闭 |
| 屏幕噪点 | 复用调色布局与全屏顶点模块，写入输出通道 | 源透明度 |
| HUD | 空描述符布局，位置与压缩颜色共 12 字节 | 源透明度 |

调色布局使用一组描述符和 128 字节片元推送常量。
HUD 没有描述符集与推送常量。
交换链图像视图由设备宿主持有，其他视图附件通过 RHI 创建与销毁。
缓冲复制、纹理上传、布局转换和多级纹理生成集中在后端。

宿主提供显示目标和诊断模式。视图按时间历史和输出格式选择遮罩与色彩编码。
调色参数由管线按着色器布局打包。伽马、提亮、镜片位移与采样位移使用 Imath 半精度转换。
相邻值的精确中点取偶数尾数。ECS 的[后处理体积](../../src/ecs/PostProcessVolume.hpp)仅负责选择与合并设置。
附加效果按[体积组件契约](volume-components.md)注册字段、默认值和混合函数。

[场景上下文](../../src/render/RenderContext.hpp)按[设备、视图与帧](render-view-resources.md#设备视图与帧)分层。
加载时从设备读取队列族与容量，从视图读取附件格式和采样数。
单帧录制使用本次提交的命令缓冲和帧槽。
队列、提交命令池和采集统计由宿主持有。
使用全幅视口和裁剪框时，录制器通过 `beginFullExtentPass` 开始通道。
子区域、级联阴影或翻转视口仍由调用方单独设置。

画面保持和屏幕特效在图中为源图和目标图声明传输用途。
`copyColorImage` 复制颜色附件的第零层与第零级。
传输前后的布局和同步由渲染图处理。
未提供此能力的录制器会报告错误。

## 屏幕效果

[运行时解析器](../../src/runtime/ScreenEffects.cpp)在主视图录制前读取当前世界。
遮屏、色差、画面偏移和故障效果各自选择最大正强度，并列时保留存储顺序。
故障相机可在合成强度为零时单独更新。任一帧保持请求生效时冻结画面。
诊断视图传入空世界，关闭以上效果。

噪声先按十秒周期对 64 个纹素中心做线性重复采样，再取各源调制结果的最大值。
曲线按路径和资产指纹复用。没有索引记录时使用资产数据库版本。
成功解码后才替换曲线，当帧未使用的缓存随解析结束释放。

运行时把标量、调制结果、贴图引用和相机请求冻结到本帧输入。
[相机目标](../../src/runtime/CameraTargetViews.cpp)通过相机注册表排序，采样与重新绘制可以分别请求。
[屏幕特性](../../src/render/features/screen_effects/ScreenFeatures.cpp)按视图配置准备帧槽、更新绑定和组合显示层。
替换资源按已提交帧的完成号回收。画面保持仅在提交成功后发布。
[视图渲染与资源寿命](../runtime/view-renderer.md)列出配置、事件与回收条件。
[解析测试](../../tests/ScreenEffectsTests.cpp)覆盖同路径刷新、尺寸错误与恢复。

## 技术演示与调试文字

开启 `--technical-sequence` 时，采集帧数须为五的正整数倍。
[演示时间表](../../src/app/TechnicalSequence.hpp)按等长章节选择原画、世界法线、内描边、阴影和性能面板。
视图、标题和采集报告使用相同的章节定义。报告区间包含起始帧，排除结束帧。

[文字与色块组装](../../src/app/HudGeometry.cpp)只生成三角形顶点。
字距在首次测量前确定。短序列可省略转场，满容量时只保留完整四边形。
宿主将有效范围一次写入当前帧的上传环。
复验见[章节与顶点测试](../../tests/HudGeometryTests.cpp)。

## 计算管线

[计算通道](../../src/render/ComputePass.hpp)将输入检查、管线创建和调度分开。
需要约束输入大小的通道在分配设备资源前调用 `requireComputeShaderHeader`。
默认上限为 1 MiB，同时检查文件头、字节对齐与魔数。
构建时由 `spirv-val` 检查程序。

单条管线使用 `createComputePipelineFromCode` 传入字节码、布局和特化常量。
创建成功或失败时都在函数内释放临时模块。
调用方持有管线与布局，按在途帧完成情况释放。
从同一模块集中创建特化变体时，由批次持有临时模块。

## 渲染图检查

[独立示例](../../examples/render-graph/README.md)提供两种队列配置和本地查看器。
完整程序使用 `--render-graph-output <新文件.json>` 导出第一张录制完成的主视图。
目录须存在，文件须为新文件，诊断和计时各自使用独立路径。
默认运行跳过快照生成与序列化。

| 操作 | 规则 | 源码 |
| --- | --- | --- |
| 编译 | 根据显式依赖与读写冲突排序，报告循环。标记输出或副作用后裁剪无关通道 | [调度](../../src/render/graph/RenderGraphSchedule.cpp) |
| 同步 | 按执行顺序跟踪访问范围、布局、队列族，产生屏障与所有权交接 | [同步](../../src/render/graph/RenderGraphSynchronization.cpp) |
| 分配 | 根据首次与末次使用位置选择兼容的临时槽位。输出保留至图末尾 | [资源](../../src/render/RenderGraph.cpp) |
| 观察 | 复制名称、声明编号、使用范围和同步参数，剥离录制回调与设备句柄 | [快照](../../src/render/graph/RenderGraphSnapshot.hpp) |
| 导出 | 由宿主写入版本 1 的 JSON。图模块只依赖设备抽象契约 | [报告](../../src/app/RenderGraphReport.cpp) |

通道和资源的 `id` 为各自声明数组的下标。
`executionOrder` 按顺序列出执行通道，`position` 为该数组的下标。
已裁剪的通道保留声明与依赖，位置为 `null`。
没有标记输出或副作用的图保留全部通道。

`firstUse`、`lastUse` 是执行位置，`handoffPass` 是复用槽位的通道编号。
多个依赖原因可以连接同一对通道，调度只计算一次入度。
跨队列时保留独立的临时槽位。
外部资源的实际释放时机由视图或设备资源所有者决定。

导出的 `submission` 是录制时的提交序号。
屏障记录 Vulkan 的阶段、访问、队列族和图像布局数值。
时间和队列实际耗时由独立的 GPU 计时报告提供。

## 网格视图

[视图装配](../../src/scenes/CharacterSceneRenderer.cpp)响应装载、准备、通道声明、提交和卸载。
[资源集合](../../src/scenes/mesh/MeshResources.hpp)管理本视图的设备引用、网格、材质与各类附件。
[特性集合](../../src/scenes/mesh/MeshFeatureSet.hpp)按[配置](../runtime/view-renderer.md#网格视图配置)选择输出路径及可选通道。

| 时机 | 数据及所有者 | 阅读入口 |
| --- | --- | --- |
| 装载 | 网格键关联设备缓冲和材质范围。异步任务使用本视图的装载上下文 | [装载器](../../src/scenes/mesh/MeshAssetLoader.cpp)、[任务列表](../../src/scenes/CharacterLoad.cpp) |
| 准备 | 材质表提供纹理偏移。特性建立程序与附件 | [管线](../../src/scenes/CharacterPipelines.cpp)、[附件](../../src/scenes/CharacterAttachments.cpp) |
| 更新 | 运行时冻结播放状态。网格帧构建器接收姿态，生成只读实例快照 | [播放](../../src/runtime/ScenePlaybackBridge.hpp)、[帧](../../src/scenes/CharacterFrame.cpp)、[实例](../../src/scenes/CharacterInstances.cpp) |
| 声明 | 场景特性和扩展共享事件排序，黑板传递本次声明的资源 | [特性选择](../../src/scenes/CharacterGraph.cpp)、[事件排序](../../src/extensions/RenderFeatureSchedule.hpp)、[网格数据](../../src/scenes/mesh/MeshGraphData.hpp) |
| 录制 | 直接绘制和视图管线按相同的通道定义读取快照。镜面视图使用单独的相机与绘制列表 | [绘制](../../src/scenes/mesh/MeshDrawEncoder.hpp)、[镜面](../../src/scenes/mesh/PlanarReflection.cpp) |
| 卸载 | 先取消待办任务并等待管线建立完成，再释放管线、附件、网格和材质资源 | [装载器](../../src/scenes/mesh/MeshAssetLoader.cpp)、[资源回收](../../src/scenes/CharacterResources.cpp) |

网格数组在准备前一次确定长度。第一个网格还为预览和播放控制提供数据。
需要 CPU 透明排序时，只为当前帧槽准备索引缓冲。
重用同一槽时沿用已有容量。

开启提交统计时，每个工作线程只改写当前录制分块的计数。
主线程在录制完成后汇总深度与材质绘制。
按序模板绘制在同一个命令缓冲中覆盖透明阶段的前后顺序。
关闭统计时跳过计数对象的分配。

## 实例快照与间接绘制

主视图和参考深度按[实例分段](../../src/scene/RenderBatching.hpp)选择网格与面方向。
只有相邻的源实例才能合并，剔除造成的空隙会结束当前段。
级联阴影逐级筛选投射者，双面管线允许镜像与普通实例合并。
材质录制在段内按节点透明度再分组，透明绘制保持原有次序。

[帧更新](../../src/scenes/CharacterFrame.cpp)按名称填入视图缓冲与实例数据。
[快照](../../src/render/SceneInstanceSnapshot.hpp)发布前核对各段的长度、范围和网格。
[`SceneDrawPolicy`](../../src/render/scene_passes/SceneDrawPolicy.cpp)在发布时解析阴影过滤、视图诊断、
形变权重、轮廓、反射开关和天空材质。录制端只保留绘制选择和共享的只读数据。
静态绘制复用检查是否请求了反射。深度通道按实际反射采样需求决定是否读取场景颜色。
发布后，主通道和深度通道共享只读可见分段。
每个级联只读取本级的可见分段。

网格黑板的 `mesh.geometry.v2` 同时发布实例快照与[录制输入](../../src/scenes/mesh/MeshRecording.hpp)。
录制输入保存帧槽、视图尺寸、附件、时间戳查询和绘制限额。帧槽负责维持附件和计数器的有效期。
局部光照在图声明期取出参数，执行器在每次回调时提供命令录制器。
蒙皮命令使用声明时选定的帧槽。级联阴影和物体阴影使用同一份实例快照。

[间接绘制](../../src/render/IndexedIndirect.hpp)按设备允许的命令数拆批。
单次多绘制要求命令槽递增且字节步长固定，步长须能用 32 位表示。
任意槽不可用时，该组使用原有回退路径。
辐射校验按实例提交槽号，统计计入每次推送与绘制。

## 分簇光照与材质粗糙度

[视图光照](../../src/scenes/CharacterLighting.cpp)先按相机投影分配灯光。
[灯光网格](../../src/render/ClusteredLightGrid.hpp)为每簇保留四个有序区间。
区间依次服务于表面、角色、表面自发光与角色混色。
着色器按区间起点和长度访问共享索引。

所有灯光对两类接收者的选择均一致时，两类共用索引。
线性顺序中，邻簇的有序成员完全相同时，后者沿用前者的表头值。
裁剪、灯序或接收掩码变化时，按当前输入重新判定。
视图在下一次分配或重新配置前读取数据，按帧写入独立的 GPU 缓冲。

[粗糙度函数](../../shaders/material_roughness.glsl)接收材质粗糙度、
法线贴图的平均法线长度和屏幕空间导数。
纹理贡献取平均法线长度相对单位长度的损失。
屏幕贡献取两个方向的导数平方和，上限为 0.25。
两项之和乘以 0.25 后加入粗糙度平方，开方后限制在 0.08 至 1。

## 场景着色器接口

[网格帧](../../src/scenes/mesh/MeshUniformBuffers.cpp)按视图和帧槽持有常量缓冲。
[绘制快照](../../src/render/scene_passes/SceneFrameSets.hpp)记录视图与特性两组句柄，材质切换只替换中间一组。
[录制器](#描述符集绑定)分别检查图形与计算管线的绑定。

| 描述符集 | 绑定 | 数据 | 字节 |
| --- | --- | --- | --- |
| 0 | 0 | [视图](../../src/render/ViewUniforms.hpp)相机基向量、帧时间、采样偏移、裁剪与视口、世界到裁剪矩阵 | 144 |
| 0 | 1 | [光照](../../shaders/scene_camera_fields.glsl)分簇、级联、探针与角色照明 | 304 |
| 1 | 1 至 52 中的活动槽 | 材质、图像、采样器和场景存储缓冲 | 按材质布局确定 |
| 2 | 0 | 面部距离场 | 48 |
| 2 | 1 | 平面反射 | 80 |
| 2 | 2 | 天空方向和基础颜色 | 80 |
| 2 | 3 | [参考相机](../../shaders/reference_camera_fields.glsl) | 112 |
| 2 | 4 | 屏幕空间反射 | 32 |
| 2 | 5 | [表面](../../shaders/surface_camera_fields.glsl)调试与无光照调色 | 80 |
| 2 | 6 | 天空细节 | 176 |
| 2 | 7 | [物体阴影光栅](../../shaders/shadow.vert)的八个页记录 | 1,024 |

[常量块](../../src/scenes/mesh/MeshShaderData.hpp)按类型独立上传，帧时间在上传时从本帧快照写入视图副本。
诊断字段 `uniformBlockBytes` 按块给出大小。`cameraUniformBytes` 保留视图、光照与特性绑定 0 至 5 的逻辑合计。
天空细节和阴影页分别使用片元与顶点阶段的独立缓冲。

[视图准备](../../src/scenes/mesh/ViewParameters.cpp)为着色视图和深度视图生成相同的采样矩阵、相机基向量和裁剪范围。天空投影与阴影级联共用相机朝向。
[反射特性](../../src/scenes/mesh/ScreenTraceParameters.cpp)先确定追踪方式，[表面特性](../../src/scenes/mesh/MaterialParameters.cpp)据此准备面部距离场、材质与单通道光照选项。
每个帧槽分别保留上次上传的常量。帧槽复用时仅写入变化的块，刷新失败后重新上传该槽的对应数据。

[材质常量](../../shaders/material_push.glsl)的前 128 字节对应 [MaterialPushConstants](../../src/render/scene_passes/SceneMaterialFrame.hpp)。
不透明辐射行宽与纹理基址按宏启用，分别从第 132 和 136 字节开始。
节点不透明度的字节偏移固定为 140。
[灯光缓冲](../../shaders/cluster_light_ranges.glsl)按 14、15、16 号槽位读取光源、范围和索引。

修改布局时同步核对宿主结构、[光源记录](../../src/render/LightBuffer.hpp)和对应的 GLSL 声明。
构建运行时着色器后运行 `AzureRender.SceneShaderLayout`。
[布局检查](../../tests/SceneMaterialFrameTests.cpp)通过 [SPIR-V 接口](../../src/rhi/SpirvInterface.hpp)读取编译产物，
核对常量块的成员位置、描述符集与绑定、结构步长以及透明通道的顶点和片元接口。
每个编译产物还会单独通过 `spirv-val` 校验。

[透明分层](../../src/render/scene_passes/SceneSurfacePipelines.cpp)与常规着色共用[网格片元输入](../../shaders/mesh_fragment_inputs.glsl)。
提前深度测试的无光照混合与投影历史都使用普通网格顶点接口。
当主材质需要额外输出物体阴影索引时，这两条路径共用一个独立模块。
顶点投影、蒙皮与参考相机选项继续生效。

## 主材质着色

[材质帧](../../src/render/scene_passes/SceneMaterialFrame.hpp)统一声明主绘制、深度、轮廓和阴影的 128 字节推送数据。
阴影读取资产特征，视图按采样与覆盖策略重算最高两位。
材质索引左移一位，最低位表示选中。头发用视角参数占用材质捕捉颜色的四个分量。

混合重放的阈值标记由[主绘制](../../src/scenes/CharacterDraws.cpp)设置。
法线模式与纹理偏移由[深度通道](../../src/scenes/CharacterDepth.cpp)写入可见性记录。
[轮廓投影](../../src/render/scene_passes/SceneOutlinePass.cpp)只更新所需字段。
[布局检查](../../tests/SceneMaterialFrameTests.cpp)按着色器的 32 个字核对输出。

[片元入口](../../shaders/mesh.frag)声明资源，按可见性、材质响应与合成顺序处理表面。
以下模块由入口按顺序引入，沿用相同的绑定、位置与特化常量。

| 阅读入口 | 核对重点 |
| --- | --- |
| [视图光照](../../shaders/material_view_lighting.glsl) | 场景与旧版光照各用严格比较。反射模式取关闭、片元追踪或计算结果 |
| [场景光源](../../shaders/material_scene_light.glsl) | 点光、聚光与方向光使用相同的距离、方向和衰减输出 |
| [表面参数](../../shaders/material_surface_profiles.glsl) | 从表面参数表读取毛发和眼球响应，按四像素组重建材质球采样梯度 |
| [投影毛发](../../shaders/material_projected_hair.glsl) | 在光源选择和覆盖判断之前准备导数，按变体积分 |
| [漫反射色阶](../../shaders/material_diffuse_ramp.glsl) | 以入射光、遮蔽和基础色计算分段响应 |
| [级联接收](../../shaders/material_cascades.glsl) | 以常量下标展开四组导数。按当前级联与相邻级联的深度范围混合 |
| [颜色合成](../../shaders/material_composition.glsl) | 保持各项相加的顺序。更新反射等分量时，将新旧分量的差值加到总量上 |

级联接收在裁剪前由所有片元执行。
合成宏的参数使用局部变量，避免重复求值。
修改后用相同的源文件入口、宏、编译器和目标环境对照各变体。

## 角色材质管线

[CharacterPipelines](../../src/scenes/CharacterPipelines.cpp) 按网格键收集材质，
依次准备采样、管线布局、各组图形管线与视图资源。
加载期间，[SceneSurfaceDemand](../../src/render/scene_passes/SceneSurfaceDemand.hpp)
对每个网格的材质做一次表面需求汇总，覆盖当前视锥外的材质。

顶点色变体要求材质声明和网格颜色流同时存在。
模板状态、叠加方式和颜色流共同组成模板管线键，单视图上限为 32 组。
带模板附件的视图遇到第 33 组时拒绝构建，诊断所需的额外键仅保留一个。
变体去重仅用于准备管线，透明物体与模板的绘制顺序由提交阶段决定。

[ScenePipelineRegistry](../../src/render/scene_passes/SceneSurfacePipelines.cpp)
复用面向、深度比较和混合设置。
临时采样模块按作用域归还，已创建的管线与布局由待发布的视图持有。
任一组失败时，资源所有者清空待发布视图，后续构建从空状态开始。

## 描述符集绑定

[设备接口](../../src/rhi/Rhi.hpp)通过 `createPipelineLayoutForSets` 按顺序接收从集合 0 开始的布局。
图形与计算录制分别调用 `bindGraphicsDescriptorSets` 和 `bindComputeDescriptorSets`。
数组只需在调用期间有效。空绑定或缺失句柄会在录制前报错。单集合实现只接受含一项的绑定请求。

[Vulkan 录制器](../../src/rhi/VulkanRhi.cpp)在独占录制期间为图形和计算维护独立的[绑定缓存](../../src/rhi/DescriptorSetCache.hpp)。
仅当布局、组数和各组句柄全部相同时才省略绑定。超过四组时完整录制并清空对应缓存。
[NullRhi](../../src/rhi/NullRhi.hpp)记录绑定顺序、写入范围和目标缓冲。测试可在刷新回调内读取映射数据。

## 局部验收

`AzureRender.Pipeline` 验证字符串选择、视图隔离和逆序回滚。
测试执行现有渲染图并记录 NullRhi 指令。
`AzureRender.NullRhiPass` 逐个注入全屏模块创建失败，核对句柄与显存释放。
重复执行同一张图时，核对本次的绘制与绑定统计。
`AzureRender.OpaqueTransparencyScratch` 交换透明和不透明网格顺序并核对资源占用。
`AzureRender.NullRhi` 检查移动后的唯一所有权、成组绑定、缓存失效与错误输入。
`AzureRender.MaterialPipelinePolicy` 验证多网格的表面需求与变体上限。
`AzureRender.ScenePipelineRegistry` 逐个中断两种纹理绑定方式的管线构建并重试。
根构建在目标 `AzureRenderCore` 定义后纳入注册片段。

```cmake
include(src/extensions/RenderPipelineTargets.cmake)
```

## 示例功能

`sample.features` 在注册表中提供 `sample.shadow-clear` 和 `sample.world-sky`。前者向深度附件写入清除值，后者向场景颜色附件绘制天空。两项均通过通道回调录制。缺省组合的绘制命令序列与 `sample` 相同。

显式选择使用 `BuiltinRendererCatalog::createPipeline`，空列表保留颜色清除。

## 功能间的逐视图数据

每次视图组装独占一个 `RenderGraphBlackboard`。
组合管线在首个事件之前发布[标准帧数据](render-view-resources.md#标准帧数据)。
功能通过类型化键共享当前图的中间结果。
命令回调按值保存执行时所需的数据，图根据通道的资源用途推导顺序。

`AzureRenderFeatures` 编译管线装配、大气、体积云和海面功能。
这些对象纳入 `AzureRenderCore`。
`AzureSceneRenderers` 持有示例功能与内置渲染器目录。
`AzureRender.ViewReflectionHistory` 验证两个视图的反射输出、提交及放弃帧后的历史归属。

## 预览视图配置

编辑器预览描述的 `renderer` 指定注册的管线标识。`sample.features` 默认启用阴影清除与世界天空。`features` 可显式列出两项标识的任意组合，空数组仅保留场景清屏。视图描述报告保存显式选择，编辑器在重建视图和切换着色器时沿用同一工厂。

```json
{"renderer":"sample.features","features":["sample.world-sky"],"extent":[192,128]}
```


## 角色场景通道

角色管线在计算预处理阶段导入骨骼、实例与网格缓冲区，并按视图发布冻结的几何输入。阴影阶段写入级联深度、瓦片深度范围和按物件分配的阴影图集。不透明阶段使用同一份几何输入和阴影结果，生成描边遮罩及屏幕空间反射。

视图雾功能管理体积纹理、参数缓冲区与合成管线。直接录制和渲染图录制共用雾体积的生成逻辑。

场景渲染器和功能共享本视图的黑板。角色阴影发布后，后续事件可读取 `character.shadow`。
录制回调持有冻结的帧描述与实例快照，设备资源由视图持有至提交围栏完成。

角色材质按可见面方向、材质类别和目标通道创建图形管线。在前台加载的 Vulkan 视图中，独立的不透明特化管线可交给准备线程并行创建。加载线程在所有任务完成后发布资源。需要补充光照、覆盖率或诊断变体的组合由加载线程维护索引。

支持严格浮点运算的设备为普通透明材质创建混合管线时，按本视图所有网格的透明材质确定特化常量。各材质共有的类别和功能位可在编译时确定，类别或功能位有差异时由着色器在绘制时读取。视图的时域采样、覆盖率和节点透明度在运行时取值。
