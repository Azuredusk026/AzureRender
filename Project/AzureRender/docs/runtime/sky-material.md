# 天空材质

透视视图可为[天空层](lighting-scenarios.md#天空层)绑定一组贴图和线性参数。
网格背景、折射前的场景快照和独立天空通道使用同一套采样。
窗口几何与室内表面在天空之后按深度遮挡，天空雾只作用于背景。
环境反射、场景高度雾和体积云由各自的特性负责。

## 关卡与光照方案

在关卡的 `renderSettings.skyMaterial` 中设置版本、资源和默认值。
下例为一张积云噪声图，路径指向项目已索引的图像资产。

```json
{
  "schemaVersion": 1,
  "maxDimension": 2048,
  "maps": {
    "cloudTexture": { "asset": "assets:/sky/cumulus.png", "srgb": false }
  },
  "clouds": { "coverage": 0.6, "thickness": 1.5 }
}
```

至少提供一张图。角度投影下的非零积云覆盖量需要 `cloudTexture`。
`maxDimension` 为 64 至 8192 的整数，默认 2048。强度图超过限值时选取过滤后的缩小层级。
强度图取红色分量。`srgb` 缺省为 `false`，源图采用 sRGB 编码时设为 `true`，按线性光过滤。
穹顶坐标偏移图使用全部四个通道，尺寸须符合上限。

### 强度图的纹理层级

每张强度图可以分别选择纹理来源和层级过滤。以下示例为星点保留制作阶段提供的各级纹理。

```json
{
  "starMap": {
    "asset": "assets:/sky/points.dds",
    "srgb": true,
    "authoredMips": true,
    "mipFilter": "nearest"
  }
}
```

在 `maps` 中设置上述条目。`authoredMips` 默认为 `false`，使用基础图按色彩空间生成缩小层级。
设为 `true` 时，加载器从 DDS 或 KTX2 的现有层级中选择首个符合尺寸上限的层，连同其后的层级上传。
允许保留部分层级，采样上限随实际层数收缩。容器缺少指定层级或尺寸序列错误时加载失败。

`mipFilter` 默认为 `linear`，在相邻层级之间插值。`nearest` 选择最近层级。两种模式均在同一层内使用双线性采样。
同一关卡各光照方案共享图像和采样设置。穹顶偏移图固定使用单层线性数据。
省略的槽位贡献零。已指定的引用必须可以解析。

光照方案在 `sky.material` 下分别覆盖 `sky`、`clouds` 和 `fog` 中的字段。
时段共享关卡图像集。切换只须更新当前帧槽的参数，贴图及尺寸由关卡统一确定。
以下片段在当前时段增加积云遮盖与雾密度。

```json
{
  "sky": {
    "material": {
      "clouds": { "coverage": 2.0 },
      "fog": { "density": 0.5, "color5": [0.7, 0.78, 0.91, 0.85] }
    }
  }
}
```

## 着色输入

| 分组 | 贴图槽 | 参数 |
| --- | --- | --- |
| 天空 | `lightScatteringMap` | `filter`、`scatter`、`saturation`、`value`、`exponent` 控制滤色、散射和渐变 |
| 星光 | `starMap` | `sky.stars` 为线性 RGB，每通道 0 至 256 |
| 银河 | `galaxyMap`、`galaxyStarMap`、`galaxyVariationMap` | `galaxyLow`、`galaxyMid`、`galaxyHigh` 三段色和 `galaxyIntensity` |
| 积云 | `cloudTexture` | `mainScale`、`detailScale`、`detailAmount`、`cohesion`、`coverage`、`thickness` |
| 高云 | `cirrusCloudTexture`、`altocumulusCloudTexture`、`cirrostratusCloudTexture`、`chemtrailsTexture` | `cirrus`、`altocumulus`、`cirrostratus`、`chemtrails`、`altoScale` |
| 雾 | `fogVariationTexture` | `variationAmount`、`variationScale`、`variationDistance` |

积云覆盖量 `clouds.coverage` 为 0 至 4 的光学叠加量，允许多层累积。`detailAmount` 为 0 至 100 的百分数。
`clouds.filter` 和 `clouds.sunFilter` 分别作用于云色和受光项。
天空层的 `cloudColor`、`cloudHighlightColor`、`highAltitudeCloudColor` 填写滤色前的线性值。
云带高度和朝向由天空层控制。基础档采样星图、主云场和距离雾。
中档加入银河、云体细节、卷云、高积云和雾扰动。高档加入银河色彩变化、卷层云和航迹云。

`fog.color1` 至 `fog.color5` 为线性 RGBA，透明度范围为 0 至 1。
首色位于眼点，其余四个距离由 `distances` 指定，均为正数且严格递增。
角度投影下，相机沿视线对四个区间分别做两点高斯积分，区间透射率按从近到远的顺序相乘。
雾密度随相对地平线的高度指数衰减。尺度高度为 `height` 乘以首段长度，地平线下使用基准密度。
角度投影下的均匀介质中，视线与地平线平行时，最大光学厚度为 `density × intensity × 透明度`。
`height`、`smoothness`、`density`、`intensity` 控制高度、过渡、密度和光学强度。
`flareColor` 和 `oppositeFlareColor` 分别表示朝光和背光方向的散射颜色。
`flareIntensity`、`flareFalloff`、`flareSquish` 分别控制散射强度、角度衰减和垂直压缩。

## 星图和云层穹顶

`sky` 与 `clouds` 各有一组独立的穹顶参数。地平线半径 `domeRadius` 在 0 至 2 之间。
默认值 0 使用角度渐变和原有图层投影。正值启用立体投影。天顶位于 `domeCenter`，默认 [0.5, 0.5]。
中心的两个分量均在 0 至 1 之间。`domeRotationDegrees` 在 −360 至 360 度之间，正向从 U 轴转向 V 轴。
半径和旋转可由穹顶赤道顶点的纹理坐标求得。

### 世界空间与网格纹理坐标

两层均可设置世界中心 `domeWorldCenter` 和世界半径 `domeWorldRadius`。中心默认为原点，
各分量的绝对值和半径上限均为 10⁷。正半径使球体固定在场景中。每个透视视图按相机位置求光线与球面的交点，
再从球心取方向并应用天空旋转。半径为 0 或相机位于球面及其外侧时，直接使用相机射线方向。

`maps.skyDomeUvOffsetMap` 和 `maps.cloudDomeUvOffsetMap` 分别校正天空和云层的立体投影。
两张图都可省略。图像为线性 RGBA8，原尺寸，单层，双线性插值，边缘钳制。
正立坐标以左上角为原点，图像行号随 V 增大。每个纹素的解析坐标取纹素中心。
从对应方向的网格交点插值得到目标 UV，减去解析坐标得到偏移。将两个分量分别按
`round(65536 × 偏移) + 32768` 编为 0 至 65535 的整数。R、G 分别保存 U、V 的高字节，
B、A 分别保存低字节。零偏移写为 `[128, 128, 0, 0]`。使用保留透明像素 RGB 的无损编码。

偏移在平铺和渐变计算之前应用。解析 UV 超出单位方形或方向的 Y 分量小于 −0.5 时直接使用解析投影。
制图时在这些边界留出零偏移保护带。网格接缝两侧的 UV 若不连续，跨接缝的纹素仍会参与插值。
角度投影忽略这组世界空间与偏移参数。

穹顶使用同一组天气滤色参数。饱和度偏移为 `sky.saturation` 减 1，明度偏移为 `sky.value`，默认偏移均为 0。
在线性 RGB 上计算 HSV，保持色相，将饱和度限制在 0 至 1，明度保留大于 1 的高光。灰色在乘 `sky.filter` 前保持中性。
天空穹顶先分别处理地平线与天顶，再按方向混合。背景雾在色带插值后滤色，保持距离与高度决定的透明度。
云层穹顶分别处理云体、上层云与受光色，再乘云层各自的滤色系数。星点与银河使用独立颜色。关闭的散射与光晕保持零贡献。
半径为 0 的角度天空沿用按亮度混合的饱和度系数。

`sky` 的穹顶以图心为原点，渐变权重为 1 减去两倍半径平方截入单位区间后取 `exponent` 次幂。
`starTiling` 控制星图平铺，`galaxyTiling` 分别控制银河三种颜色使用的空间频率，各分量允许 0.01 至 64，默认为 1。
基础档采样星点。中档加入分布、星尘和变化图。高档叠加不同尺度的明暗变化。
星点单独限幅，银河保留高动态范围。分数平铺以源图左下角为起点，散射图与星图共用穹顶投影。

天空穹顶使用[背景雾层](../../shaders/sky_dome_fog.glsl)。以相机远裁面为背景深度，按每个像素的视线方向换算距离。
变化图对 `variationDistance` 以内的距离做扰动。距离开方后乘 `density` 得到色带坐标。
相邻距离点之间同时插值颜色与透明度，超过最后一段时保持第五色。
`height` 表示地平线处的遮盖比例，`smoothness` 表示高度过渡占穹顶直径的比例。
零过渡在地平线处硬切。遮盖比例乘 `intensity` 后限幅，再乘色带透明度和近端淡入系数。
光源方向经过垂直压缩，前向和背向散射按雾色亮度叠加。每个视图独立使用自己的远裁面。

向穹顶传入最终生效的深度系数 `fog.density` 和遮盖强度 `fog.intensity`。
前者决定采到哪一段雾色，后者决定雾色与背景的混合比例。
对于按基础密度叠加天气效果、再由大气倍率缩放深度的管线，
先计算当前天气密度 `D`，再写入 `density = D × 大气倍率` 和 `intensity = D`。
切换天气时从该时段的基础配置重新合成。参见[雾层输入核对](../acceptance/a2-dome-weather-2026-12-30.md)。

`clouds` 的穹顶用三角格点生成连续云体，`mainScale` 与 `detailScale` 为相对图幅的百分数。
`cutoff` 控制云缘覆盖阈值，取值 0 至 1，默认为 0.5。轮廓由屏幕空间导数抗锯齿。
`coverage` 表示云层叠加量，超过一层后 `thickness` 控制直射光消光。
`cloudBankHeight`、`cloudBankVariation` 和 `cloudBankOpacity` 控制地平线云带。
云缘按到最近云团中心的距离平方生成，中档使用一层，高档使用三层。亚像素细节平滑过渡到平均值。
云带和积云在交叠处累加厚度，受光比例随厚度减小，完全遮光处保留云体底色。程序云体可省略积云贴图。

下面的独立方案片段让星图和云层使用不同的地平线半径。时段间可以共用同一批贴图。

```json
{
  "sky": {
    "material": {
      "sky": { "domeRadius": 0.4, "starTiling": 4, "galaxyTiling": [10, 8, 6] },
      "clouds": { "domeRadius": 0.3, "mainScale": 20, "cutoff": 0.5 }
    }
  }
}
```

[字段和范围](../../src/render/sky/SkyMaterial.hpp)、[资源解析](../../src/runtime/LevelSkyMaterial.hpp)、[逐层计算](../../shaders/sky_material_layers.glsl)及[穹顶计算](../../shaders/sky_dome.glsl)共同定义该接口。
