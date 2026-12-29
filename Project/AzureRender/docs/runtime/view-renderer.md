# 视图渲染与资源寿命

## 附件池

窗口、编辑视口与离屏视图各自持有一个 `RenderTargetPool`。资源池归设备线程所有，生命周期对应视图的一个尺寸和格式版本。每个可复用的图像槽包含 HDR 颜色、深度、法线和显示遮罩。

离屏实例额外允许读回。深度采样使用独立的深度视图，含模板的帧缓冲使用双平面视图。

`RenderTargetPool::multisample` 检查采样数、深度模板策略和设备能力。MSAA 源按在途帧分配，解析目标按图像槽选择。解析与时序重建共享同一组单采样目标。

主视图可以向 `temporal` 提供共享运动矢量目标。离屏视图独立持有历史。

图像栅栏完成后才能复用槽位。关闭视图时，先完成在途提交，依次释放使用附件的特性、帧缓冲、重建与解析资源、附件池和设备。池创建失败时回收已分配的视图和图像。

## 视图声明

主视图和离屏视图通过 `ViewRenderer::renderFrame` 导入同一组附件，按实际采样模式提交场景通道和解析通道。只有场景提供运动矢量和有效的帧状态时才使用时序历史。队列接受提交后发布历史，录制取消时放弃候选。

`RendererProfile::named` 提供 `standard-3d`、`layered-2d`、`pathtracing` 和 `depth-only`。离屏调用方可在 `RenderViewDescriptor::profile` 指定配置。配置的特性标识必须唯一，`describe` 返回当前配置与特性列表。

`depth-only` 直接暴露场景深度，跳过时序、调色和 RGBA 输出分配。调用方通过 `sampleForGraph` 同时取得纹理视图、图资源和采样布局。跨帧复用保持深度只读布局。深度输出不提供 RGBA 读回。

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

`ViewRenderer::openScreen` 为一个输出版本建立 `ScreenFeatures`。每个视图独立注册 `IExecutableRenderFeature` 工厂，按 `RendererProfile.features` 选择实例。相同事件按注册顺序声明。

| 事件 | 特性 |
| --- | --- |
| `BeforePostProcess` | `layered-2d`、`lens` |
| `PostProcess` | `bloom`、`display` |
| `AfterPostProcess` | `screen-chromatic`、`screen-move`、`screen-glitch`、`screen-blackout`、`screen-noise`、`screen-signal`、`frame-hold` |

帧槽退休后，宿主传入 `ScreenFrameInput` 并调用 `prepareFrame`。此时可以装载贴图、分配资源、替换特效实例和更新描述符。`renderFrame` 通过黑板提供本视图的相机、光源、阴影、图资源与显示遮罩，按实际启用的特性组装渲染图。

帧输入存活至队列接受提交或录制失败。成功时调用 `submitted` 发布定格历史，失败时调用 `abandoned` 放弃候选。所有使用该输出版本的提交完成后才能调用 `closeScreen`。
