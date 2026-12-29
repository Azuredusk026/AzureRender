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

## 注册与求值

项目在组件注册表封存前调用 [registerVolumeComponent](../../src/runtime/VolumeComponents.hpp)。
每种效果提供独立 C++ 值类型、稳定类型名、版本、字段元数据和混合函数。
类型默认构造值用于初始设置和新建组件。
注册表共用反射编码、迁移、反序列化和范围校验。

[混合规则](../../src/ecs/IVolumeComponent.hpp)由注册表持有，数据由世界持有。
同一注册表拒绝重复类型名、重复值类型和空混合函数。
编辑器预览和运行世界按同一注册表安装组件。
新增效果可在[独立组件用例](../../tests/render/VolumeComponentTests.cpp)中查看注册与重开示例。

每帧从视图的基础设置开始，调用 [applyActivePostProcessVolume](../../src/ecs/PostProcessVolume.hpp)。
全局、球体和盒体共用时间窗口与距离衰减。
混合结果通过 `RenderSettings::featureSettings` 发布只读快照。
功能使用 [FeatureSettingsBag](../../src/render/FeatureSettingsBag.hpp) 的 `find<T>(typeId)` 读取。

空指针表示没有激活的扩展设置，类型不匹配会报告错误。
混合函数只写本次求值的局部结果，失败时保留原有视图设置。
已有镜头管线同时读取投影到 `RenderSettings::lens` 的值。
新增功能直接读取快照。
