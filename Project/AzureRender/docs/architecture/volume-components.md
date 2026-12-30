# 体积组件与视图设置

## 场景数据

体积实体使用 `azure.post-process` 保存影响范围、时间窗口、优先级和权重。
`layer` 取 0 至 31，省略时为 0。
相机掩码的第 N 位选择第 N 层。兼容入口默认选择全部层。
`channelMask` 控制内置调色与泛光，取 0 时只混合附加组件。

镜头组件 `azure.volume.lens` 与体积放在同一实体。
雨滴和涟漪强度取 0 至 1，模糊半径取 0 至 12。
焦距和清晰范围取 0.01 至 100000。
下列数据在第二层创建全局镜头体积。

```json
{
  "azure.post-process": {
    "type": "azure.post-process", "version": 1,
    "data": {"enabled": true, "layer": 2, "weight": 0.5, "channelMask": 0}
  },
  "azure.volume.lens": {
    "type": "azure.volume.lens", "version": 1,
    "data": {"rain": 1.0, "weatherFirst": true}
  }
}
```

镜头连续量从当前视图基础值线性混合。
布尔量在单层有效权重达到 0.5 时采用该层取值。
体积按优先级从低到高应用，同优先级下编号较小的实体最后应用。
未声明的效果保留其他层的结果。

## 内置特性

[显示控件](../../src/runtime/volume/DisplayVolumes.hpp)与[表面控件](../../src/runtime/volume/SurfaceVolumes.hpp)共用版本 1 的组件封装。
每一个组件提供整组目标值。组件内部省略的字段使用该类型的默认值。缺席的组件保留先前的混合结果。

| 类型 | 参数与行为 |
| --- | --- |
| [azure.volume.bloom](../../src/render/features/bloom/BloomSettings.hpp) | `enabled`、`threshold`、`strength`、`softKnee`、`scatter`。扩散比例为 −1 时沿用已有设置，首次混合显式数值时可从当前金字塔的扩散比例起算 |
| [azure.volume.color-grading](../../src/render/features/color_grading/ColorGradingSettings.hpp) | 曝光、色调映射、饱和度、对比度、色彩增益、暗部、伽马、暗角和色差。保留当前视图的 LUT 资源和采样偏移 |
| [azure.volume.lens](../../src/render/features/lens/ScreenLensSettings.hpp) | 雨滴、涟漪、焦距、清晰范围和天气顺序 |
| [azure.volume.screen-effects](../../src/render/features/screen_effects/ScreenEffectsSettings.hpp) | `blackout`、`chromatic`、`move`、`glitch`、`signal`、`frameHold`、`noise` 决定哪些效果可参与本次视图。开启噪点时取 `noiseOpacity` 与活动噪点的较大值 |
| [azure.volume.face-sdf](../../src/render/features/face_sdf/FaceSdfSettings.hpp) | 面部距离场开关、镜像、阈值、过渡宽度和阴影颜色作用于已准备的距离场资源。鼻影与下颌参数保留在设置快照与采集记录中 |
| [azure.volume.ocean](../../src/render/features/ocean/OceanViewSettings.hpp) | `foamScale`、`roughnessBias`、`reflectionScale` 作用于选中的海面。频谱种子、资源分辨率和模拟时间由海面维护 |
| [azure.volume.layered-2d](../../src/render/features/layered2d/Layered2DSettings.hpp) | `view` 选择模式，`light`、`weather`、`blur` 分别调节光照、天气和模糊 |

`azure.post-process` 的掩码通道与类型化组件按同一优先级排序。
同一实体先应用掩码通道，再应用各类型的值。离散模式和布尔量采用 0.5 的切换阈值。

## 注册与求值

项目在组件注册表封存前调用 [registerVolumeComponent](../../src/runtime/VolumeComponents.hpp)。
每种效果提供独立 C++ 值类型、稳定类型名、版本、字段元数据和混合函数。
类型默认构造值用于初始设置和新建组件。
注册表共用反射编码、迁移、反序列化和范围校验。

[混合规则](../../src/ecs/IVolumeComponent.hpp)由注册表持有，数据由世界持有。
同一注册表拒绝重复类型名、重复值类型和空混合函数。
编辑器预览和运行世界按同一注册表安装组件。
新增效果可在[独立组件用例](../../tests/render/VolumeComponentTests.cpp)中查看注册与重开示例。

[求值器](../../src/runtime/VolumeComponents.cpp)从本次相机的基础设置开始，按时间、图层和距离求出有效权重。
当有类型化组件生效时，`RenderSettings::featureSettings` 发布本视图的只读结果。
功能通过 [FeatureSettingsBag](../../src/render/FeatureSettingsBag.hpp) 的 `find<T>()` 或 `find<T>(typeId)` 读取。
类型未参与时返回空指针，类型冲突时抛出异常。混合失败保留原有视图设置。

[关卡默认值](../../src/render/features/FeatureDefaults.hpp)提供版本 20 的可编辑字段。
泛光、调色、镜头、面部距离场和二维分层保留关卡字段名与工具读写入口。
混合完成后，旧消费端读取上述五种类型的投影。屏幕效果、海面和其他可选组件从只读结果取值。

旧关卡的通道掩码只创建实际参与混合的调色和泛光字段。缺少这两种注册规则时，显示组件仍将
已参与的通道投影回当前相机。同一实体先混合旧通道，再混合类型化组件。没有显式扩散比例时，
泛光保留继承状态。首次出现显式覆盖时从当前视图的扩散比例开始插值。

开关状态变化时，泛光按实际发光强度插值，关闭端点的发光量为零。权重为零时保留原设置，
权重为一时保留目标的开关与可编辑强度。两端都关闭时只混合可编辑强度。
仅有原有掩码通道时直接混合关卡字段，沿用空快照。
[关卡编解码](../../src/runtime/volume/LevelSurfaceControls.hpp)接受 `faceMirror`、`noseShadow`、`jawShadow` 与 `faceShadowColor`。写入时仅保存偏离默认值的这四项。
各相机独立求值，序列化关卡时保留实体与基础设置。
