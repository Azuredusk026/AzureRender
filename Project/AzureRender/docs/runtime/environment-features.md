# 环境特性

## 组件选择

视图按关卡中 `renderSettings.featureIds` 的配置装配渲染特性。
每帧准备时，各特性按场景快照的节点顺序查找组件。
同一类型有多个组件时，首个启用的组件提供本帧参数。
已挂载的同类组件全部停用时，对应特性停用。

| 渲染特性 | 组件类型 | 缺少组件或场景快照时的行为 |
| --- | --- | --- |
| `environment.atmosphere` | `azure.atmosphere` | 大气停用 |
| `environment.fft-ocean` | `azure.ocean-surface` | 使用默认海面 |
| `environment.volumetric-clouds` | `azure.volumetric-cloud` | 使用默认云层 |

大气组件的 `enabled` 默认为 `false`。
关卡需挂载该组件并将 `data.enabled` 设为 `true`。
启用后，大气特性在计算预处理阶段发布太阳光。
天空阶段生成光照查找表，供海面和云层采样。
移除组件后，下一帧停止发布太阳光和大气光照。

## 光照与岸线

体积云优先读取当前视图发布的太阳光。
独立运行时，体积云按相同顺序读取启用的大气组件。
缺少有效大气组件时，云层使用 `EnvironmentSun` 的默认值。

海面只读取所选节点上启用的 `azure.shoreline`。
每帧重新确定岸线和弯曲参数。
视图持有本帧的参数副本，节点引用仅在准备阶段有效。

## 验证入口

`AzureEngine.EnvironmentComponents` 检查大气启用、停用和移除。
`AzureRender.FftOceanGpu` 与 `AzureRender.CloudTransportGpu` 检查多节点选择。
`AzureRender.Pipeline` 验证大气切换与独立云层的组合行为。
