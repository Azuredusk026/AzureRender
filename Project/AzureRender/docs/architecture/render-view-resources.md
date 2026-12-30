# 渲染视图资源

每个视图在组装渲染图时持有一个 `RenderGraphBlackboard`。功能以 `RenderGraphKey<T>` 发布和查找本次组装所需的值。主视图与捕获视图可以用同名键发布各自的资源句柄。句柄指向的资源由图或外部资源所有者管理。

`publish` 对空名称和重复发布抛出 `std::invalid_argument`。`find` 在键缺失时返回空指针，在名称匹配而类型不符时抛出 `std::logic_error`。必需输入使用 `require` 读取。

键缺失时，异常包含资源名称。查找结果的生命周期随本视图黑板。

Release 用例 `AzureRender.RenderGraphBlackboard` 覆盖双视图隔离、缺项、类型冲突和重复发布。接口及夹具来源为 `cef6ea1`。

## 设备、视图与帧

[宿主适配器](../../src/render/RenderContext.hpp)为当前调用方保留直接字段访问。
各字段只有一份存储。新功能按使用期限接收下表中的参数。
场景输入由 [SceneFrameData](../../src/render/SceneFrameData.hpp) 传入。

| 层 | 入口 | 生命周期 |
| --- | --- | --- |
| [设备](../../src/render/RenderDeviceContext.hpp) | `deviceContext()` | 逻辑设备代次内借用后端、分配器、功能位与容量上限 |
| [视图](../../src/render/RenderViewContext.hpp) | `viewContext()` | 视图拥有尺寸、格式、采样、场景数据和阴影目标。加载输入仅在同步初始化时有效 |
| [单帧](../../src/render/RenderFrameContext.hpp) | `frameContext(board)` | 声明期间借用黑板与录制数据。回调按值捕获必要字段，附件保留至提交退休 |

声明期间使用 `frame.recording` 读取命令缓冲、帧槽和附件。
`frame.blackboard` 所指的黑板仅供这次视图声明使用。
渲染线程在提交前等待录制工作线程结束。
视图销毁先等待在途工作，再归还目标和设备借用。

[天空通道](../../src/render/sky/SkyPass.cpp)在加载阶段读取设备后端与帧槽上限。
尺寸变化仅更新视图宽高比。
[阴影和天空功能](../../src/scenes/SampleRenderFeatures.cpp)按值捕获目标句柄与尺寸。
图回调在声明黑板销毁后仍可执行。

## 标准帧数据

[组合管线](../../src/extensions/RenderPipeline.cpp)在首个事件之前发布[标准帧数据](../../src/render/UniversalFrameData.hpp)。
独立视图和每次图组装分别创建黑板。
无扩展的旧渲染器可以继续自行声明资源。

| 键 | 值类型 | 来源与约束 |
| --- | --- | --- |
| `universal::camera` | `UniversalCameraData` | 相机快照、投影尺寸、光栅尺寸、采样、帧槽和[体积设置](volume-components.md) |
| `universal::resources` | `UniversalResourceData` | 本图的颜色、深度、法线、阴影与可选运动、遮罩资源。未提供的句柄为 `UINT32_MAX` |
| `universal::resolved` | [UniversalResourceData](../../src/render/UniversalResourceData.hpp) | [视图渲染器](../../src/render/ViewRenderer.cpp)在屏幕功能声明前发布解析后的附件。启用多重采样时，场景写入源附件，显示功能读取解析结果 |
| `universal::opaqueColor` | `std::uint32_t` | [表面快照](../../src/scenes/mesh/SurfaceSnapshot.cpp)发布可选颜色编号。[屏幕功能](../../src/render/features/screen_effects/ScreenFeatures.cpp)用 `find` 检查可用性 |
| `universal::lighting` | `UniversalLightData` | 共享冻结场景中的灯光数组，缺失快照时读取视图灯光。空指针表示没有灯光输入 |
| `universal::shadows` | `UniversalShadowData` | 阴影资源编号、图集尺寸、级联数、过滤模式和阴影设置 |

功能通过 `board.require(universal::resources)` 取得附件编号。
资源编号仅适用于当前图，必须另行声明读写用途。
[示例功能](../../src/scenes/SampleRenderFeatures.cpp)分别读取阴影与颜色资源。
[双视图用例](../../tests/render/UniversalFrameDataTests.cpp)核对采样、投影与光照快照的隔离。

## 虚拟资源与设备执行

功能在声明通道时调用 `createTransientImage` 或 `createTransientBuffer`，用 `markOutput` 声明输出，用 `markSideEffect` 保留外部副作用。没有显式执行根的图执行全部通道。编译后的图通过 `realizeResources` 向资源池取得本次提交的租约。

提交围栏完成后，池的所有者调用 `retireFrame`。外部历史资源由视图持有，并在下一帧导入最终状态。

`AzureGraph` 编译渲染图和瞬态池，`AzureRhi` 编译设备后端。两个目标分别生成静态库，`AzureRenderCore` 公开链接两者。设备以 `supportsImage` 查询形状、格式和用途支持。

来源为 `4a5a356` 和 `cf234e8`。Release 夹具在 RTX 4060 Laptop GPU 完成三维、数组和普通二维图像的提交与释放。

## 瞬态资源别名与屏障

资源池按图的实际执行顺序复用物理槽。相同形状、格式、样本数与用途的图像，以及相同大小和用途的设备缓冲区，可在存活期互斥时共用一次分配。新资源以显式写入开始时，首个屏障同步物理槽的先前访问。

输出资源保留至图末尾。主机可见缓冲区独占租约。

Vulkan 后端合并同一通道中不同图像的屏障。同一图像的连续状态转换按声明顺序逐条提交。资源测试覆盖相容与不相容的描述、存活期重叠、输出保留、真实设备批量转换和完成围栏后的销毁。

## 动态渲染

设备创建时查询 Vulkan 1.3 的动态渲染能力。主命令缓冲区通过 `supportsDynamicRendering()` 报告设备已启用的功能。示例场景使用动态渲染清除 D32 阴影附件，写入前后显式转换布局。依赖子通道、其他深度格式和传统录制器的通道使用对应的渲染通道及帧缓冲区。

`AzureRender.GraphVulkanImages` 在设备上清除颜色附件，将结果复制到主机并逐像素验证，同时检查传统录制器的能力声明。

## 计算队列

[设备宿主](../../src/app/DeviceSwapchainHost.hpp)持有图形队列与可选计算队列。
打开[帧执行宿主](../../src/app/FrameExecutionHost.hpp)时，`FrameExecutionDevice` 传入队列句柄与队列族。
两族不同时，帧槽按图的声明选取队列。共用队列族时沿用图形命令缓冲区。
计时报告的 `deviceExecution` 记录队列族和动态渲染能力。

跨队列传递独占缓冲区或图像时，用 `rhi::splitQueueOwnership` 生成相同资源范围的释放和获取屏障。生产队列录制释放并发出信号量，消费队列等待信号量后录制获取。提交者同步访问队列并持有资源，直到相关围栏完成。场景通道按自身的数据依赖选择执行队列。

`AzureRender.QueueOwnership` 比较 32 MiB 复制与 32768 条记录稳定排序的串行和并行提交，核对完整排序输出。重叠下界使用两项设备耗时之和减去两次提交至设备空闲的墙钟时间。各项设备耗时由所在队列的起止时间戳计算。

## 描述符布局

### 动态渲染附件

图形管线通过 `GraphicsPipelineDesc::dynamicAttachments` 声明颜色、深度和模板格式。颜色格式按位置与混合状态一一对应。传统管线填写 `renderPass`。

动态路径需要设备启用 Vulkan 1.3 动态渲染或 Vulkan 1.2 的 `VK_KHR_dynamic_rendering` 扩展。录制时使用与管线格式匹配的附件视图。

分配器的 `createImage3D` 以三维尺寸创建体纹理，`createImage2DArray` 以平面尺寸和层数创建数组。两个入口都接受像素格式、用途和 mip 层数，通过同一分配器释放。

### 角色描述符

角色渲染器通过 `ResourceAccessProfile` 校验设备已启用的描述符索引功能和各着色阶段的容量。满足条件的布局使用索引访问，常规设备可使用每材质固定描述符。请求绑定后更新时，还需满足对应功能及设备上限。命令行参数 `--disable-bindless` 可在支持索引的设备上验证固定布局。

## 跨队列录制

使用 `RenderGraph::setQueue(pass, RenderGraphQueue::AsyncCompute)` 标明可用计算队列的命令通道。
通道通过 `use` 声明各图像和缓冲区的访问。计算采样使用 `ComputeSampled`。
[帧执行宿主](../../src/app/FrameExecutionHost.cpp)向图编译器提供可用的队列族。

独立队列按图的执行顺序录制连续的队列区段。资源换队列时，生产者释放所有权，消费者获取所有权。区段之间以信号量传递执行顺序。

帧末将资源归还图形队列，最后一次提交触发该帧围栏。帧槽的命令池与信号量在围栏完成后复用。跨队列图的虚拟资源各自分配物理槽。

## 角色蒙皮

`src/scenes/CharacterSkinning.cpp` 管理角色变形缓冲区、计算蒙皮描述符、命令录制和静态姿态输出缓存。帧提交后确认缓存槽的代次，取消提交时丢弃本帧的记录。角色场景渲染器负责安排资源创建和帧内调用顺序。

## 编辑器视口缩放

停靠面板调整尺寸时，宿主等待在途帧结束，重建视图附件并调用 `onViewportResize`。组合管线将尺寸通知交给场景渲染器和逐项挂载的功能。单采样角色视图可复用渲染通道及图形管线，重新分配快照、描边附件与描述符。

采样数、反射或参考深度等资源条件要求重选附件时，角色视图执行完整重建。交换链重建使用 `onSwapchainRecreate`。
