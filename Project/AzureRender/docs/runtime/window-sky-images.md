# 窗景图像材质

常驻光照项目在 `scenery.images` 按窗景键声明图像表面。发布器按启用状态、材质顺序和 Shader 名称定位唯一的静态网格，使用源纹理引用解析 PNG。网格需要 UV0、独立绘制叶节点和可定位的父变换。产物保留源顶点、索引和遮挡关系，复用原始资源的其他窗景保持原样。

```json
{
  "Lunar": {
    "materials": ["disc", "rim"],
    "shader": "Universal Render Pipeline/Unlit",
    "texture": "_BaseMap"
  }
}
```

基础材质读取 `_BaseColor`、`_Surface`、`_Cull` 和 `_AlphaClip`。裁切层按 `_Cutoff` 写入深度。加光层使用透明加色合成，允许等深片元。

材质数量超过子网格数量时，发布器在最后一个子网格上依次重放额外材质。存在多个网格或槽位顺序不明确时，发布器拒绝重放。

## 分时段遮罩

单材质分支可用 `replace` 指定同一窗景内原有绘制项的完整材质序列。配置 `mask` 和 `periods` 后，每个光照预设对应一个独立材质，索引按源环境枚举填写并保持唯一。遮罩默认将红通道用作透明度，`maskMode` 也支持逐通道相乘的 `rgba`。

```json
{
  "Lunar": {
    "materials": ["disc_low"],
    "shader": "Sky/Masked",
    "texture": "_MainTex",
    "mask": "_AlphaMask",
    "replace": ["disc", "rim"],
    "periods": {
      "day": {"index": 0, "tint": "_Day"},
      "sunset": {"index": 1, "tint": "_Evening"},
      "night": {"index": 2, "tint": "_Night"},
      "cloudy": {"index": 3, "tint": "_Cloud"}
    }
  }
}
```

运行时 `Scenery` 按当前窗景和时段选中一份材质。临时剧情预览、恢复和离开窗景都会同步关闭上一份表面。

## 光带边缘

光带单独使用 `scenery.surfaces.band`。源高度以局部坐标记录时采用 `heightSpace: local`，按父变换归算世界高度。
当渐变需要在几何边界处衰减至透明时，使用 `heightSpace: bounds`。
该模式使用单个无附加变换网格的 `POSITION` 高度范围，并保留源峰值比例、HDR 颜色和运动参数。
