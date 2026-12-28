# 关卡光照与窗外天空

透视相机可直接在程序化背景中绘制云层和星空。
角色渲染器和独立天空通道共用同一组世界方向采样。
需要云体内部散射或海面反射时，使用[大气和体积云](../architecture/environment-features.md)。

## 天空层

在关卡节点上挂载版本 1 的 `azure.sky-layer`。
按场景节点顺序使用第一个启用的组件。
天空的底色、亮度和朝向取自渲染设置。
正交视图、纯色背景、外部环境图和摄影棚背景沿用各自的采样方式。

| 字段 | 取值 | 含义 |
| --- | --- | --- |
| `enabled` | 布尔值 | 控制本层参与选取 |
| `cloudCoverage` | 0 至 1 | 云量，0 表示晴空 |
| `starIntensity` | 0 至 8 | 星光的线性强度，0 表示关闭 |
| `horizon` | −0.75 至 0.75 | 地平线仰角的正弦，负值降低云带 |

相机平移和帧号不参与噪声采样。星点按视线的像素覆盖范围滤波。
云层在星光之后合成。背景与网格共用曝光、辉光和调色。
天空层不修改环境反射贴图和烘焙数据。

## 关卡配置

`.azurelevel` 顶层的 `lightingScenario` 接受版本 1 的配置。
光照在预制体展开后解析。派生的天空节点和方向光只属于运行时。
保存关卡时保留源配置。旧版只有烘焙名称的关卡沿用原有缺省值。

```json
{
  "lightingScenario": {
    "schemaVersion": 1,
    "preset": "gallery-evening",
    "mainLight": {
      "direction": [-0.8, -0.24, -0.56],
      "colorTemperature": 3900,
      "intensity": 1.1,
      "replaceDirectional": true
    },
    "sky": {
      "color": [1, 0.21, 0.09],
      "intensity": 1.06,
      "cloudCoverage": 0.45,
      "starIntensity": 0,
      "horizon": -0.13,
      "replaceNodes": ["old-backdrop"]
    },
    "interiorLights": [
      {"id": "reading-light", "enabled": true, "intensity": 0.4, "color": [1, 0.65, 0.29]}
    ],
    "renderSettings": {
      "exposure": 0.1,
      "shadowDistance": 8,
      "bloomEnabled": true,
      "bloomThreshold": 0.9,
      "bloomStrength": 0.12,
      "vignetteStrength": 0.16
    }
  }
}
```

示例中的 `old-backdrop` 指向现有关卡的渲染节点。
`reading-light` 指向 `lights[].id`。
使用示例时替换为本关卡的标识。没有对应物件时可省略相关数组。

- `mainLight.direction` 是光线传播的世界方向。引擎将非零向量归一化。
  `color` 使用线性 RGB，优先于 1000 至 40000 K 的色温近似。
  `replaceDirectional` 关闭关卡中其他方向光。窗框投影来自级联阴影。
- `sky` 选择程序化背景。颜色各通道取 0 至 1，亮度取 0 至 32。
  `replaceNodes` 显式停用旧背景网格。重复标识和无效引用会阻止加载。
  窗框和透明玻璃保留自身几何与材质。
- `interiorLights` 按灯光标识调整启用状态、颜色和强度。
  缺少目标时记录诊断。重复标识会阻止加载。
- `renderSettings` 复用关卡的曝光、阴影距离、滤波半径和后期控制。
  支持 `faceSoftness` 和版本 1 的 `nprLighting`。
  相机、管线和资产引用由关卡负责。

Unity 导入配置将各组参数存放在 `lightingScenarios` 中。
键名与对应烘焙名称一致。编译器写入版本号和 `preset`。
独立关卡保留各自的光照贴图与辐照度绑定。
