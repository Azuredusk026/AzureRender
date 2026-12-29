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
