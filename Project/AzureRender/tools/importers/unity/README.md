# Unity 导入器

## lilToon 材质

导入器沿 `Material.m_Shader` 的 GUID 查找 ShaderLab 声明。普通版、隐藏裁剪版、透明版及其组合变体按声明选择渲染通道。变体先读取父材质，再依次应用子材质的覆盖与清空操作。声明、材质和贴图都参与依赖摘要计算。

每个识别出的材质把序列化参数写入 glTF 与独立材质的 `extras.unityLilToon`，格式版本为 1。四类字段保留源精度和名称。

| 字段 | 内容 |
| --- | --- |
| `floats`、`integers` | 浮点参数、开关和整型标记，包括关闭功能的配置 |
| `colors` | RGBA 四通道，保留 HDR、负值和透明度 |
| `textures` | 非空贴图的 GUID、文件 ID、工程相对路径、Unity 原始缩放与偏移、当前文档的纹理索引 |
| `shader` | ShaderLab 声明名及源资产标识 |

同一材质内相同的贴图引用共用图像。各槽位独立保留 UV。表面基础色与主贴图取自 `_Color` 和 `_MainTex`。导入报告的 `profile.matchedBy` 记录识别结果，`textureSlots` 列出非空槽位。源属性的保留范围与原生渲染支持范围分别核对。其他着色器继续使用既有属性映射。

重复字段、非有限数值、循环继承和无法解析的贴图会使导入停止。独立夹具见 [test_unity_liltoon.py](../../../tests/importers/unity/test_unity_liltoon.py)。

## Volume 与 Beautify

导入器沿场景的 `sharedProfile` 解析独立或内嵌组件。脚本类型按程序集与 MonoScript 文件 ID、完整类标识或脚本命名空间识别。报告的 `effects` 同时保留组件来源、完整参数和启用的覆盖项。全局 Volume 按优先级与权重混合。局部 Volume 沿用原生空间后期栈。

| Unity 输入 | 原生控制 |
| --- | --- |
| `bloomIntensity`、`bloomThreshold`、`bloomSpread` | Bloom 强度、阈值和散射 |
| `brightness`、`contrast`、`saturate` | 亮度倍率按以 2 为底的对数换算为曝光 EV，后两项对应对比度与饱和度 |
| `tonemap` | Linear 关闭曲线，ACES 启用曲线并应用前置曝光 |
| URP `LiftGammaGain` | 分通道提升、伽马和增益，增益计入原生色调乘数 |

关闭的覆盖项保留在来源记录中。ACES Fitted、AGX 和非单位曲线后亮度需要对应的原生控制，当前写入诊断。覆盖值超出原生范围时导入停止。独立夹具见 [test_unity_volume_effects.py](../../../tests/importers/unity/test_unity_volume_effects.py)。
