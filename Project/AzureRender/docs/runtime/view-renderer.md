# 视图渲染与资源寿命

## 附件池

窗口、编辑视口与离屏视图各自持有一个 `RenderTargetPool`。资源池归设备线程所有，生命周期对应视图的一个尺寸和格式版本。每个可复用的图像槽包含 HDR 颜色、深度、法线和显示遮罩。

离屏实例额外允许读回。深度采样使用独立的深度视图，含模板的帧缓冲使用双平面视图。

`RenderTargetPool::multisample` 检查采样数、深度模板策略和设备能力。MSAA 源按在途帧分配，解析目标按图像槽选择。解析与时序重建共享同一组单采样目标。

每个视图的 `ViewSampling` 根据场景能力准备 MSAA 和时序重建。时序重建持有运动矢量目标与独立历史，场景借用运动矢量目标。场景切换后，`publish` 只向支持多重采样的场景发布已准备的解析资源。

图像栅栏完成后才能复用槽位。关闭视图时，先完成在途提交，依次释放使用附件的特性、帧缓冲、重建与解析资源、附件池和设备。池创建失败时回收已分配的视图和图像。

### 光栅通道和阴影图集

视图通过 `RenderTargetPool::prepareRasterPass` 一次建立各图像槽的帧缓冲。
`SceneRasterPass` 保存不可变的附件布局和设备句柄。设备、颜色、法线、深度格式和模板清除策略一致时，
新尺寸的池可复用同一通道。帧缓冲随原池销毁。创建失败时回收这一批帧缓冲，允许原池重试。

`DirectionalShadowTarget` 为每台相机分别持有深度图、图像视图、采样器、渲染通道和帧缓冲。
读取图集外部时返回浮点不透明白。图集按整图同步片段与计算着色器读取和深度写入。
离屏颜色输出使用独立的边缘钳制采样器。关闭阴影的离屏配置保留单像素深度绑定，级联数为零。

## 离屏视图退休

尺寸请求在当前图像的读者全部完成时立即分配新目标。存在在途读者时，`complete` 收到对应提交号后执行分配。新目标首次绘制完成前，采样接口不会返回旧内容。

缓存读者和新绘制分别记录提交号。取消候选提交时还原读者的最后使用号。释放句柄时将仍有读者的资源留在退休列表。服务析构时仅在存在未完成的读者或写者时调用等待回调。

## 提交与失败恢复

窗口与离屏相机向 `ViewRenderer` 传递同一份候选帧输入。队列接受后，`submitted` 按该输入通知屏幕特性和场景，并发布时序历史。提交前发生异常时，`abandoned` 放弃本次候选。输入引用的对象须保留到通知结束。

`RenderViewService::schedule` 在调用场景更新前登记参与者。任一相机更新或声明失败时，服务自动撤销本批次中已开始的相机。服务恢复请求和上次成功的输出，再向调用方传递异常。尚未开始的相机保留原有请求。
调用方丢弃失败的渲染图，使用更大的提交号重新调度。外层再次调用 `cancel` 返回 `false`。图声明成功后若编译、录制或入队失败，调用方负责取消尚未入队的候选。

## 视图声明

主视图和离屏视图通过 `ViewRenderer::renderFrame` 导入同一组附件，按实际采样模式提交场景通道和解析通道。只有场景提供运动矢量和有效的帧状态时才使用时序历史。队列接受提交后发布历史，录制取消时放弃候选。

`RendererProfile::named` 提供 `standard-3d`、`layered-2d`、`pathtracing` 和 `depth-only`。离屏调用方可在 `RenderViewDescriptor::profile` 指定配置。配置的特性标识必须唯一，`describe` 返回当前配置与特性列表。

`depth-only` 直接暴露场景深度，跳过时序、调色和 RGBA 输出分配。调用方通过 `sampleForGraph` 同时取得纹理视图、图资源和采样布局。跨帧复用保持深度只读布局。深度输出不提供 RGBA 读回。

## 视图黑板

每次调用 `renderFrame` 创建一个独立黑板，按本视图的投影、渲染尺寸、特性设置与光源发布 `UniversalFrameData`。
`kRendererProfile` 提供当前配置。使用多重采样时，`universal::resources` 指向多样本绘制附件，`universal::resolved` 指向解析后的单采样附件。
场景可发布 `universal::opaqueColor`，供遮屏特性读取本视图的不透明快照。显示特性在声明结束前复制所需数据。

API 23 扩展可以实现 `registerViewPasses` 消费该黑板。仅需一次绘制的扩展仍可实现 `registerPasses`。

`SamplerDesc::borderColor` 接受 Vulkan 核心的六个预设值，默认为浮点透明黑。边界色参与纹理缓存匹配。
使用 `CLAMP_TO_BORDER` 时，着色器对纹理外区域的读取使用此值。C++ 扩展按当前头文件编译。
相机数据持有[体积组件](../architecture/volume-components.md)的只读设置。场景扩展按当前 API 重新编译并注册。
迁移旧渲染器时，将播放输入移至运行时，按 `SceneFrameData::playback` 读取时间和片段，使用当前接口重新编译并注册。

## 场景特性排序

`ISceneRenderer::sceneFeatures` 提供当前视图持有的场景特性。视图负责分步装载、逐帧准备与卸载。

调度器在声明期间借用列表，合并扩展特性，按照 `RenderPassEvent` 稳定排序。同一阶段的相同事件按场景特性顺序和扩展注册顺序声明。图资源读写和显式依赖决定执行顺序及通道裁剪。

单通道场景可以保留默认的空指针返回值，由调度器按阶段调用 `registerStagePasses`。返回空列表表示该视图关闭全部场景特性。

## 网格视图配置

`CharacterSceneRenderer` 为网格视图装配特性。配置在加载前确定，改变网格特性集合需要重新载入视图。
同一配置可在两帧之间修改相机、动画、材质和已经准备的照明选项。

| 配置标识 | 实现 | 职责 |
| --- | --- | --- |
| `skinning-culling` | `SkinningAndCullingFeature` | 实例、蒙皮、可见性、层次深度和运动矢量 |
| `shadows` | `ShadowFeature` | 级联投影、对象阴影页和阴影历史 |
| `opaque-transparent` | `OpaqueAndTransparentFeature` | 不透明快照、聚类光照、PBR、风格化材质、透明和雾效绘制 |
| `reflections` | `ReflectionFeature` | 镜面相机请求、平面反射、屏幕空间反射和历史 |
| `outline-post` | `OutlineAndPostFeature` | 描边遮罩、轮廓外壳和局部读取子通道 |
| `depth-only` | `DepthOnlyFeature` | 单独输出不透明和裁切网格的设备深度 |

每个网格视图选择 `skinning-culling`，再从两种输出中选择一种。
彩色输出使用 `opaque-transparent`，可独立选配阴影、反射和描边。
深度输出使用 `depth-only`。混合透明与叠加材质不写入深度，遮罩贴图和节点透明度参与覆盖判定。主视图的深度预填偏移只用于预填通道。
当前深度输出复用场景帧缓冲，开始绘制时一并清除颜色附件。深度管线关闭颜色写入，省去材质着色、环境预过滤、阴影、反射、描边和显示合成。

```cpp
RenderViewDescriptor view;
view.rendererId = "character";
view.profile = RendererProfile{"solid", {"skinning-culling", "opaque-transparent"}};
```

`MeshAssetLoader` 按帧预算推进装载。装载开始时复制视图设置，准备完网格后停止借用调用方的网格表和准备缓存。
只有已就绪的视图允许复用。装载失败后需要卸载当前视图，卸载时清空待办工作并等待在建管线退出，再释放特性和资源。
`MeshPrograms` 维护材质布局与程序变体，`MeshFrameBuilder` 构造帧状态和只读实例快照。
运行时的 `ScenePlaybackBridge` 持有播放进度，渲染线程只读取 `ScenePlaybackSnapshot`。
录制回调保留相应帧槽的实例、材质、相机和绘制选择。下一帧可以在另一个已退休的帧槽准备。

平面反射通过 `FeatureCameraStack` 请求目标纹理相机。宿主将请求交给 `CameraRegistry`，网格特性消费返回的视图与句柄。
镜面被关闭或缺少可见来源时只清理相应附件。图执行使用本次声明时的镜面绘制列表。

## 目标纹理相机

`CameraTargetViews` 接受运行时生成的 `CameraTextureRequest`。每个请求有稳定的相机标识和独立输出尺寸。提供相机姿态时，通过 `CameraRegistry` 登记 `TargetTexture`，由注册表检查投影、重复写入、缺失依赖和依赖环。

`sample` 单独控制读取。只提交相机姿态可以预热图像，只请求采样可以读取最近一次成功绘制的图像。图像尚未产生时，调用方得到空结果。调用方通过渲染图资源声明实际读写关系。

关卡通过 `stage` 为资源版本准备一次场景描述，通过 `prepare` 分帧预载目标。多个目标共用每帧准备预算和主视图的网格准备缓存。相机按关卡资源版本激活。关卡切换时，服务在旧目标最后一次被队列使用的提交完成后释放它们。

`ScreenCameraSource` 把屏幕失真效果的投影参数转换为视图请求。主相机的姿态、投影偏移与校准参数保持原值。通过 `RendererProfile` 关闭 `screen-glitch` 时，该来源不提交相机请求。

自有附件的特性通过 `RenderViewContext::resolveFeatureCameras` 提交帧内相机栈。每个 `FeatureCameraTarget` 使用独立标识和栈内唯一的非零附件句柄。运行时注册目标纹理相机和消费所有目标的基础相机，检查相机姿态与依赖关系，按依赖顺序返回目标。特性负责将返回的句柄绑定到本帧附件，并声明图资源读写。

## 屏幕特效输入

运行时在准备视图前调用 `ScreenEffectResolver::snapshot`。快照保存本帧的标量、曲线采样结果和解析后的纹理路径。特效在渲染线程读取快照。场景卸载和组件更新只影响下一次采样。

## 屏幕资源替换

`SubmissionRetirement` 按最后一次已接受的提交号保留旧资源。设备线程在帧槽栅栏返回后推进完成号，释放已无读者的资源。录制取消时，候选提交号不会成为释放条件。

不透明颜色由场景视图持有，黑屏特效仅绑定渲染图提供的采样视图。屏幕纹理支持两种采样格式时采用整数纹理坐标。设备缺少单精度最近偶数舍入声明时，由主机预先计算时间相位。

## 显示绑定

`DisplayBindings` 在帧准备阶段更新已完成的帧槽。每个槽分别持有网格常量、调色查找表和两套显示描述符。两套描述符分别供启用和关闭 Bloom 时使用，纹理视图来自本帧获得的图像槽。

调色查找表的标识包含路径、资源指纹、文件长度和写入时间。载入成功后，新帧槽使用新查找表。其余槽保留旧资源直至再次准备。载入失败时保留上次成功的查找表并向调用方报告错误。

## 显示合成

`ScreenComposition` 按声明顺序处理显示底图、读取前一层副本的滤镜、叠加层和 HUD。图像复制、目标重用和读回均在渲染图声明资源用途。编辑视口可以独立指定显示尺寸和外层界面输出尺寸。

定格捕获保存未绘制 HUD 的合成结果。回放只读取已提交的定格图像。外层界面在实时、捕获和回放三种状态下都能绘制。

## 特性生命周期

`ViewRenderer::openScreen` 为一个输出版本建立 `ScreenFeatures`。显示特性持有显示管线与描述符布局。每个视图独立注册 `IExecutableRenderFeature` 工厂，按 `RendererProfile.features` 选择实例。相同事件按注册顺序声明。

| 事件 | 特性 |
| --- | --- |
| `BeforePostProcess` | `layered-2d`、`lens` |
| `PostProcess` | `bloom`、`display` |
| `AfterPostProcess` | `screen-chromatic`、`screen-move`、`screen-glitch`、`screen-blackout`、`screen-noise`、`screen-signal`、`frame-hold` |

帧槽退休后，宿主传入 `ScreenFrameInput` 并调用 `prepareFrame`。此时可以装载贴图、分配资源、替换特效实例和更新描述符。`renderFrame` 通过黑板提供本视图的相机、光源、阴影、图资源与显示遮罩，按实际启用的特性组装渲染图。

帧输入存活至队列接受提交或录制失败。成功时调用 `submitted` 发布定格历史，失败时调用 `abandoned` 放弃候选。所有使用该输出版本的提交完成后才能调用 `closeScreen`。
