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

至少提供一张图。非零积云覆盖量需要 `cloudTexture`。
`maxDimension` 为 64 至 8192 的整数，默认 2048。超过限值时选取过滤后的缩小层级。
图像作为单通道强度场使用，取红色分量。`srgb` 缺省为 `false`，源图采用 sRGB 编码时设为 `true`，按线性光过滤。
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
相机沿视线对四个区间分别做两点高斯积分，区间透射率按从近到远的顺序相乘。
雾密度随相对地平线的高度指数衰减。尺度高度为 `height` 乘以首段长度，地平线下使用基准密度。
在均匀介质中，视线与地平线平行时，最大光学厚度为 `density × intensity × 透明度`。
`height`、`smoothness`、`density`、`intensity` 控制高度、过渡、密度和光学强度。
`flareColor` 和 `oppositeFlareColor` 分别表示朝光和背光方向的散射颜色。
`flareIntensity`、`flareFalloff`、`flareSquish` 分别控制散射强度、角度衰减和垂直压缩。

[字段和范围](../../src/render/sky/SkyMaterial.hpp)、[资源解析](../../src/runtime/LevelSkyMaterial.hpp)及[逐层计算](../../shaders/sky_material_layers.glsl)共同定义该接口。
