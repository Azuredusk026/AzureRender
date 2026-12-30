# 2D 分层渲染与实时打光

> 文档类型：渲染架构
> 状态：生效
> 更新日期：2026-12-29
> 适用范围：分层场景、光照与共享后期

将 `azure.game-ui` 的 `asset` 指向项目内的 `.azure2d`。
第 1 版保留 RmlUi 图元和文字。
第 2 版在共享后期前绘制线性颜色图层。
可选的 `ui` 指向独立的 RmlUi 文档，承载对话和按钮。

省略 `ui` 时，图层场景跳过 RmlUi 文档和字体加载。
键盘、鼠标和滚轮输入交由游戏处理。

## 场景示例

以下内容可直接保存为 `layers.azure2d`。
矩形使用纯色。画布原点在左上角，单位为设计像素。
视口按比例铺满并居中裁剪。

```json
{
  "schemaVersion": 2,
  "size": [1280, 720],
  "ambient": [0.36, 0.42, 0.65],
  "temperature": 6100,
  "camera": [0, 0],
  "lights": [
    {"kind": "point", "vector": [510, 290, 700], "range": 950, "color": [1, 0.65, 0.3], "intensity": 2},
    {"kind": "directional", "vector": [1, -1, 0.7], "color": [0.3, 0.5, 1]}
  ],
  "effects": {"focus": 0.6, "aperture": 6, "rain": 0.6, "beams": 0.4, "bokeh": 0.25},
  "items": [
    {"id": "sky", "kind": "rectangle", "rect": [0, 0, 1280, 720], "color": "#344263"},
    {"id": "panel", "kind": "rectangle", "rect": [190, 50, 400, 590], "depth": 0.6, "color": "#c58a55"}
  ]
}
```

立绘使用以下图元。图片路径相对场景文件。
`image` 和差分图使用直通透明度的 sRGB 颜色。
法线与遮罩读取线性通道，全部贴图共享 UV。
资产数据库跟踪基础图、差分图、法线、遮罩和界面。

```json
{
  "id": "actor", "kind": "sprite", "rect": [340, 0, 600, 720],
  "image": "actor.png", "normal": "normal.png", "mask": "mask.png",
  "variants": ["blink.png"], "depth": 0.65, "parallax": 0.8,
  "rim": 0.9, "emission": 1.4, "sway": 3, "breath": 2
}
```

| 字段 | 约定 |
| --- | --- |
| `size`、`items` | 画布各轴为 1 至 8192。图元为 1 至 256 个，标识唯一。 |
| `rect`、`color` | 依次为左、上、宽、高。默认白色，支持 `#RRGGBB` 和 `#RRGGBBAA`。 |
| `depth`、`parallax` | 深度 0 最远，1 最近，同深度保留文档顺序。视差默认等于深度，范围为 −4 至 4。 |
| `ambient`、`temperature` | 环境 RGB 默认白色，各通道 0 至 8。色温为 1500 至 15000 K，6500 K 为中性点。 |
| `lights` | 最多 8 盏。线性颜色各通道 0 至 8，强度为 0 至 32，默认 1。 |
| `vector` | 点光用 XYZ 坐标。图层 Z 为深度乘画布高度，正向朝观察者。方向光用指向光源的非零向量。 |
| `range` | 仅点光必填，范围为 1 至 100000 像素。 |
| `normal`、`mask` | 法线默认朝前，绿色正向朝上。遮罩 RGBA 分别控制直射光可见性、边缘光、自发光和柔动，默认全白。 |
| `rim`、`emission` | 默认关闭。强度上限分别为 8 和 16。 |
| `sway`、`breath`、`hair`、`water` | 分别指定摆动、呼吸、发丝和水波幅度。各为 0 至 128 设计像素。 |
| `motionRate`、`phase` | 时间倍率范围为 0 至 16，默认 1。相位为 −1000 至 1000 弧度，默认 0。 |
| `flipY` | 垂直翻转全部贴图的采样坐标，可用原图制作倒影。 |
| `effects` | 焦点 `focus` 默认 0.5。离焦半径 `aperture` 为 0 至 32 像素。 |
| `rain`、`ripple`、`beams`、`bokeh` | 范围为 0 至 1，默认关闭。光束起点 `origin` 使用归一化坐标，默认 [0.25, 0.1]。 |

[文档解析](../../src/assets/Scene2D.cpp)拒绝未知字段和越界引用。
每图元最多 32 个差分，总图像候选不超过 512 个。
同一路径按颜色、法线和遮罩语义分别缓存。
单轴最多 8192 像素，每个场景的总预算为 64 Mi 个纹素。

## 网格柔动与粒子分层

[顶点着色器](../../shaders/layered_2d.vert)对启用柔动的图元生成 32 × 40 网格。
静止图元只需 6 个顶点。遮罩 A 控制位移权重。
呼吸固定底边，发丝在两侧沿发梢方向延迟相位，水面叠加两组行进波并固定四边。
角色主体和表情层使用相同的呼吸、倍率与相位，发丝只作用于主体。
位移会改变顶点的画布坐标和打光位置。幅度应结合图元大小设置，过大的位移会折叠网格。

场景根字段 `particles` 最多包含 16 个发射器。
每个发射器可设 1 至 1024 个粒子，总数上限为 4096。标识和图元共享命名空间。

```json
{
  "id": "maple", "kind": "leaves", "depth": 0.48, "parallax": 0.4,
  "count": 26, "seed": 94, "size": 6, "speed": 37, "wind": -46, "color": "#ff8a3af2"
}
```

`rain` 为随风倾斜的雨丝，`dust` 为上浮光尘，`leaves` 为翻转落叶。
`size` 是半径或半长，范围为 0.1 至 128 设计像素。
速度 `speed` 为 0 至 4096，横风 `wind` 为 −4096 至 4096，单位为设计像素每秒。
整数种子 `seed` 为 0 至 65535。`color` 使用 sRGB 颜色和线性透明度。

[计算着色器](../../shaders/layered_particles.comp)由种子、序号与绝对时间计算位置、旋转、尺寸和透明度。
[粒子通道](../../src/render/features/layered2d/LayeredParticles.cpp)按帧槽上传发射器参数。
`layered-2d-particles` 写入 `layered-2d-instances`，图编译器为顶点阶段安排读取屏障。
绘制按深度从远到近合并图元和发射器，同深度先画图元，再按声明顺序画粒子。
离场画面独立使用 `layered-2d-previous-particles` 和另一组实例缓冲。
无可见粒子时省略计算通道。材质和深度诊断视图只显示图元。

## 帧状态与图形资源

主线程通过 `GameUi::layeredState()` 修改[演出状态](../../src/assets/Layered2DState.hpp)。
相机偏移叠加在场景相机上，缩放以画布中心为基点。
图元按标识设置位移、透明度、缩放和差分编号。
编号 0 为基础图，1 至 N 对应差分顺序。

演出时间驱动柔动和天气效果，暂停演出时保持当前相位。
新关卡即使沿用相同路径，也会重建图层状态和界面。
编辑模式按文档和资产版本更新图层，播放时使用运行时实例。

`lightVectors` 按从零开始的灯光序号覆盖向量。
焦点和天气覆盖值留空时沿用文档值。
参数越界、图元缺失和差分编号无效会中止该帧声明。

[渲染器](../../src/render/features/layered2d/Layered2D.cpp)持有贴图和每个在途槽的灯光缓冲。
每个槽在栅栏完成后更新，绘制命令只读帧快照。
重建视口或更换场景时，宿主等待提交完成再释放资源。

1. `layered-2d-lighting` 按深度绘制，输出预乘透明度的 `layered-2d-radiance`。
2. `layered-2d-composite` 采样中间图并叠加到场景颜色。雨滴和水波折射作用于图层。
3. 共享 Bloom 和调色通道处理合成结果。RmlUi 在显示阶段绘制。

光束为屏幕空间散射近似。投影遮罩由美术提供。
离焦使用分层采样，不读取三维深度缓冲。
底层三维场景的显示掩码和描边设置保持有效。
高亮图层的线性颜色上限为 64000，为半精度天气合成预留余量。

### 热区坐标

[Layered2DProjection](../../src/assets/Layered2DProjection.hpp)统一图层绘制、视口编辑和运行时命中的像素密度与镜头偏移。
密度取视口和画布的宽比、高比中较大者，再乘以镜头缩放。
画布中心对齐视口中心。绑定图层时，先绕图元中心应用姿态缩放、加上位移，再扣除视差和投影偏移。
柔动和天气只影响可见网格。指针矩形按图层的刚性姿态计算，避免目标随发丝和水波晃动。

`["regions", ["id", "label", x, y, width, height, "layer"]]` 设置当前命中列表，空层名使用画布。
非空列表需要场景挂载 RmlUi 文档，纯渲染场景仅接受清空操作。
一批最多 256 个矩形。该行紧接画面命令，位于可选的转场行之前。
`["regions"]` 清空列表，`reset` 同时清空热区和其他画面状态。
[剧情热区](../runtime/visual-novel.md#视口热区)由导演动态筛选，离场帧仅保留画面。

### 双画面转场

场景 `rules` 最多登记 16 张相对路径纹理。
依赖扫描与打包包含这些纹理，加载时使用线性 UNORM 采样。
同一场景内，脚本与预览只能选择已登记的纹理。

普通帧沿用单通道合成。转场帧由两个分层绘制通道生成输入。
`layered-2d-previous` 输出冻结的 `layered-2d-outgoing`。
`layered-2d-lighting` 输出当前的 `layered-2d-radiance`。
两者使用独立的逐帧灯光缓冲。离场颜色图在每个在途槽首次使用时分配。

`layered-2d-transition` 读取两张图及可选灰度纹理。
[转场着色器](../../shaders/layered_transition.frag)按各自的时钟计算天气。
合成在线性 HDR 中进行，沿用预乘透明度。
镜头、泛光与调色处理合成后的画面。对话界面在其后绘制。

[工作台](../../src/plugins/narrative/panels/LayeredPreviewControls.hpp)提供离场节点与转场模式选择。
选择 `Bypass screen transition` 查看同一时刻的入场画面。
法线、遮罩、深度和天气前视图直接显示当前图层。

### 分层景深与透明轮廓

离焦半径按 `abs(depth - focus) × aperture × Defocus` 计算。
单位为画布设计像素，`Defocus` 为工作台倍率。
半径除以姿态缩放后的图元宽高，得到两轴的 UV 半径。
再乘各贴图的宽高，即为对应的纹素半径。

相机缩放和视口适配等比例改变图元与离焦范围的屏幕尺寸。
[片元着色器](../../shaders/layered_2d.frag)取画布半径与屏幕半径中较小的数值。
该值不超过 0.35 像素时保持清晰，达到 1 像素时完全启用离焦。
图元外的面积按透明处理，颜色与透明度等比例衰减。

矩形采样范围裁到图元内后分为四格。
放大时可合并四格的双线性权重，先预乘纹素再插值。
加权后的透明度取样本范围内的值，保持不透明区域完整。
覆盖多个纹素时，按格子和屏幕像素中较大的范围选择 mip。

法线和遮罩在基础色透明度加权的中心各采样一次。

每个离焦片元最多读取九次基础色，光照计算一次。
轮廓只在图元内柔化，向外扩散需在原图中预留透明边距。
[颜色 mip](../../src/assets/TextureMipChain.hpp) 分别平均线性 RGB 和透明度。
缩小时，透明纹素中的底色仍可能影响轮廓。

### 编辑器中的参数更新

[剧本会话](../runtime/visual-novel.md#外部修改与试玩)同时校验来源和游标取样。
在同一文档、场景路径与资产绑定版本下，渲染器核对当前场景对象和[资源布局](../../src/assets/Layered2DBindings.hpp)。
画布、界面、规则图、图层顺序与贴图集合保持一致，粒子发射器标识、顺序与容量保持一致时，
`Layered2D::updateParameters` 在编排下一帧前替换只读场景。
灯光、发光、柔动和粒子模拟参数进入现有帧槽。
该路径复用纹理、描述符和粒子缓冲，保留在途帧的资源。
布局变化由重新打开项目时的完整资源加载处理。

## 工作台验收

在[工作台](render-workbench.md)选择 `Draft Presets → 2D Layers`。
`Sequence Preview` 选择节点后，`Preview in Viewport` 提供 `Mesh` 和 `Particles`。
两个开关同时作用于入场与离场样本，保持采样时间，支持撤销与重做。
`Layer View` 可选合成、天气前、基础色、法线、遮罩、深度或关闭。
关闭仅跳过图层绘制。场景和脚本的共享后期继续生效。
`2D Lighting`、`Weather`、`Defocus` 的倍率为 0 至 2，默认 1。
草稿可撤销。通过 `Apply to Level` 应用后保存关卡。

图面板的 `2D Layers` 控件切换图层绘制。
选中图层节点或中间颜色资源可切换视口预览。
预览仍经过共享调色。使用 `Live Telemetry` 固定条件并比较耗时。
逐通道记录 GPU 时间，CPU 时间按工作台标注的录制范围统计。

[文档测试](../../tests/Scene2DTests.cpp)覆盖立绘、分层和非法输入。
[录制测试](../../tests/Scene2DWorkflowTests.cpp)覆盖矩形、柔动和资源释放。
[依赖测试](../../tests/Scene2DDependencyTests.cpp)覆盖资源失效与包移动。

[Vulkan 回读](../../tests/Layered2DGpuTests.cpp)比较两种尺寸下的像素和泛光响应。
测试在黑色和彩色背景上核对不透明区域，并验证半透明轮廓的混合。
侧光测试通过改变光向，分别核对法线与遮罩的响应。
实机画质和设备性能需使用 Player 与编辑器分别采集。

## Lua 演出控制

脚本在 `update` 中调用 `self:ui_layers`。
托管脚本通过同一绑定调用 `UiLayers`。
每批提交 1 至 320 行连续数组，省略的属性沿用当前状态。
首行可用 `{"reset"}` 恢复文档值。

```lua
local time = 0
function update(dt)
    time = time + dt
    local offset = math.sin(time * 0.7)
    self:ui_layers({
        {"camera", 15 * offset, 0},
        {"zoom", 1.04},
        {"pose", "panel", 0, 3 * offset, 1, 1, 0},
        {"light", 0, 510 + 120 * offset, 290, 700},
        {"exposure", 0.2 * offset},
        {"bloomStrength", 0.3},
        {"rain", 0.35 + 0.15 * offset}
    })
end
```

| 命令 | 参数顺序与范围 |
| --- | --- |
| `pose` | 图元标识、偏移 X、偏移 Y、透明度、缩放、差分编号 |
| `motion` | 图元标识、摆动和呼吸幅度。幅度各为 0 至 128 像素。 |
| `deform` | 图元标识、发丝幅度、水波幅度、时间倍率、相位。范围与场景字段一致。 |
| `particle` | 发射器标识、透明度。值为 0 至 1，覆盖发射器颜色的 A 通道。 |
| `light` | 灯光序号、X、Y、Z |
| `lightColor` | 灯光序号、线性 RGB 和强度。范围与场景灯光一致。 |
| `ambient`、`temperature` | 环境 RGB 各为 0 至 8，色温为 1500 至 15000 K。 |
| `camera`、`zoom` | 相机偏移 X、Y，缩放单独传入。缩放为 0.01 至 100。 |
| `projection` | 横纵偏移和基准深度。偏移乘以图元深度与基准深度的差。 |
| `lightScale` | 环境光和直射光的倍率，范围为 0 至 8。 |
| `layeredLight`、`layeredWeather`、`layeredBlur` | 灯光、天气与离焦倍率各为 0 至 2。 |
| `aperture` | 图层离焦半径为 0 至 32 像素。 |
| `focus`、`rain`、`ripple`、`beams`、`bokeh` | 单值为 0 至 1。 |
| `exposure`、`saturation`、`contrast` | 曝光为 −8 至 8 EV，饱和度和对比度为 0 至 2。 |
| `tint`、`vignetteStrength` | RGB 各通道为 0 至 2，暗角强度为 0 至 1。 |
| `bloomStrength`、`bloomThreshold` | 强度为 0 至 2，零值关闭辉光。阈值为 0 至 8。 |
| `bloomSoftKnee`、`bloomScatter`、`lutContribution` | 泛光软膝、散射和 LUT 权重分别为 0 至 1。 |
| `whiteBalance` | 色温和色调两个分量各为 −100 至 100。 |
| `gradeLift`、`gradeGamma` | RGB 三分量分别为 −1 至 1 和 0.2 至 4。 |
| `lensRain`、`lensRipple`、`lensRadius` | 全屏雨滴、波纹各为 0 至 1，离焦半径为 0 至 12 像素。 |
| `lensWeatherFirst` | 布尔值。为真时先执行镜头天气，再执行全屏离焦。 |
| `time` | 节点时刻，0 至 86400 秒。Story v2 的采样器自动提供。 |

`rain` 和 `ripple` 作用于图层合成。带 `lens` 前缀的命令作用于[全屏镜头](render-workbench.md#编排镜头效果)。
全屏参数与图层轨道共用时间轴。显式传入 0 会在本帧关闭对应效果。

`render.layered2d` 返回上一绘制帧的只读状态。
内容包括采样来源、相机、灯光、姿态、检查通道与后期配置。运行时还提供活动热区的设计矩形和实际 UI 包围框。
[双端回放](../../examples/visual-novel/tests/test_replay.py)在截图的下一步读取该状态。

[命令处理器](../../src/runtime/Layered2DCommands.hpp)先验证全批，再替换帧状态。
错误操作保留上一批成功状态。
脚本在 `init` 中提交时先验证命令，初始化成功后在下一帧执行。
界面实例已更换时丢弃待执行的图层命令。

[后期合成](../../src/render/features/layered2d/Layered2DPost.hpp)只写本帧配置。
工作台草稿可覆盖演出预览结果。
[脚本回归](../../tests/ScriptRuntimeTests.cpp)覆盖演出更新和非法差分回退。
