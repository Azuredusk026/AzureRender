# 后期 Volume 混合

在关卡节点添加 `azure.post-process` 组件并启用。
[注册描述](../../src/runtime/RenderComponentRegistration.cpp)定义属性、范围和默认值。
版本 1 的缺省权重为 1，起点为零，持续时间和周期均为零。
缺省配置保留最高优先级的完整调色结果。

## 设置与时钟

| 字段 | 范围和用途 |
| --- | --- |
| `enabled` | 启用该节点，默认关闭。 |
| `priority` | −1000 至 1000，数值越大越晚混合。 |
| `weight` | 0 至 1，控制该节点的最大混合比例。 |
| `startSeconds` | 首次开始时间或周期中的开始偏移。 |
| `durationSeconds` | 激活长度，0 表示从开始偏移起持续一个完整周期。无周期时，0 表示持续生效。 |
| `fadeInSeconds`、`fadeOutSeconds` | 淡入和淡出的长度，默认均为零。 |
| `periodSeconds` | 重复周期，0 表示单次生效。 |
| `overrideWhiteBalance` | 启用时混合 `whiteBalanceTemperature` 与 `whiteBalanceTint`，各为 −100 至 100。 |
| `overrideBloomShape` | 启用时混合 `bloomSoftKnee` 和 `bloomScatter`，各为 0 至 1。 |
| `overrideLutContribution` | 启用时混合当前 LUT 的权重 `lutContribution`，范围为 0 至 1。 |

时间单位为秒，范围为 0 至 604800。
开始偏移应小于非零周期。
激活长度可跨越周期边界，最长为一个周期。
淡入和淡出合计不得超过激活长度，无限时长要求淡出为零。

Player 与编辑器播放优先采用模拟演出时间。
工作台定位到二维轨道节点时采用节点内的秒数。其他编辑预览采用帧时间。
时段按传入时间直接求值，支持暂停和离线定步采集。

## 世界空间与观察点

版本 1 的空间字段可省略，缺省体积在全局生效。
中心和观察点都使用世界坐标，距离单位为米。
盒体与世界坐标轴对齐，节点变换不参与求值。

| 字段 | 范围和用途 |
| --- | --- |
| `shape` | 整数。0 为全局，1 为盒体，2 为球体。默认值为 0。 |
| `center` | 世界空间中心，按 X、Y、Z 排列，默认为 `[0, 0, 0]`。 |
| `halfExtents` | 盒体的三个半尺寸，均须大于 0，默认为 `[1, 1, 1]`。 |
| `radius` | 球体半径，须大于 0，默认为 1。 |
| `blendDistance` | 体积向外过渡的距离，须大于或等于 0，默认为 1。 |

所有空间数值均须有限。
Player 和编辑器将所选渲染相机的世界位置作为 `applyActivePostProcessVolume` 的第五个参数。
参数类型为 `std::optional<std::array<float, 3>>`，默认值为 `std::nullopt`。
缺少观察点或任一坐标非有限时，只采样全局体积。

观察点在体积内或边界上时，空间系数为 1。
体积外取观察点到表面的最短欧氏距离 `d`。
盒体按最近的面、棱或角计算，球体按球心距离减去半径计算。
当 `d` 达到混合距离时，空间系数为 0。

过渡区内取 `u = 1 - d / blendDistance`，空间系数为 `u²(3 - 2u)`。
曲线在过渡区两端的斜率均为零。
混合距离为零时，观察点一旦离开边界就停止采样。

## 分通道覆盖

`channelMask` 默认为 −1，使用完整基础调色和三个可选覆盖开关。
非负整数按位选择生效字段，零表示全部关闭。未选中的字段沿用低优先级结果。

| 位号 | 按位号升序对应的字段 |
| --- | --- |
| 0 至 2 | `exposureEv`、`saturation`、`contrast` |
| 3 至 5 | `tint`、`lift`、`gamma` |
| 6 至 8 | `vignetteStrength`、`vignetteInner`、`vignetteOuter` |
| 9 至 11 | `whiteBalanceTemperature`、`whiteBalanceTint`、`lutContribution` |
| 12 至 14 | `bloomThreshold`、`bloomSoftKnee`、`bloomScatter` |
| 15 | `bloomStrength` 与 `bloomEnabled` 共同控制发光能量 |
| 16 | `toneMode` 在有效权重达到 0.5 时切换。0 关闭，1 为 Neutral，2 为 ACES。 |
| 17 | `fringeGreen` 与 `fringeBlue` 分别控制色散，范围为 −0.05 至 0.05。 |

例如 `channelMask` 为 513 时，第 0 位与第 9 位生效。
进入该区域会改变曝光和色温，其他调色值沿用下层设置。

## 示例

以下节点在每个 24 秒周期的第 20 秒开始激活。
至下一个周期的第 4 秒结束，首尾各用 2 秒过渡。
低优先级的常驻节点可以提供基础照明。

```json
{
  "type": "azure.post-process",
  "version": 1,
  "data": {
    "enabled": true,
    "priority": 10,
    "weight": 0.8,
    "startSeconds": 20,
    "durationSeconds": 8,
    "fadeInSeconds": 2,
    "fadeOutSeconds": 2,
    "periodSeconds": 24,
    "exposureEv": -0.45,
    "overrideWhiteBalance": true,
    "whiteBalanceTemperature": -15,
    "whiteBalanceTint": 4,
    "overrideBloomShape": true,
    "bloomSoftKnee": 0.35,
    "bloomScatter": 0.7
  }
}
```

要将示例限制在盒体内及其过渡区，可将下列字段并入 `data`。

```json
{
  "shape": 1,
  "center": [10, -2, 3],
  "halfExtents": [8, 9, 7],
  "blendDistance": 2
}
```

观察点在 `[19, -2, 3]` 时，离盒体表面 1 米，空间系数为 0.5。
第 21 秒的时间系数也是 0.5，最终权重为 `0.8 × 0.5 × 0.5 = 0.2`。
可在盒内添加同心的球体，设 `shape` 为 2、`radius` 为 3。
将球体优先级设为 20，使其在盒体效果上继续混合。

## 逐帧求值

[混合器](../../src/ecs/PostProcessVolume.hpp)从当前帧的场景设置开始。
零权重和停用节点直接跳过。
时间淡入和淡出也采用三次平滑插值。
节点权重、时间系数和空间系数相乘后参与混合。

全局与局部体积共用优先级，按数值从小到大处理。
同优先级按实体编号从大到小处理，较小编号最后生效。

每个节点提供完整的曝光、色彩、暗角和泛光配置。
主参数按权重线性混合。泛光开关切换时按输出能量渐变。

散射优先采用当前视图值，未指定时采用宿主分配值。
附加覆盖开关默认关闭，其他节点可单独调整这些属性。

反射校验拒绝越界参数、非法时段和无效空间字段。
运行时跳过无效时段、非有限权重和几何参数无效的局部体积。
[图层控制](../architecture/layered-2d.md)的显式值作用于混合结果。
[工作台草稿](workbench-presets.md)可覆盖编辑预览。

[设置测试](../../tests/EngineSettingsTests.cpp)覆盖单节点兼容性和叠加顺序。
测试还覆盖循环边界、空间衰减、嵌套体积、无效输入、回读和泛光开关。
