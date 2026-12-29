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

## 场景光源与投影

`SceneLights` 从场景的 Light、Transform 与渲染器生成世界空间记录。光线沿 Unity 局部正 Z 轴传播，转换到引擎后按父子旋转合成方向。位置使用完整世界矩阵。方向与位置分别计算，避免父物体的镜像或非均匀缩放扭曲光线。

场景启用状态由时段根节点、父级开关和组件开关共同决定。可选启动脚本支持无条件的 `Awake` 字面量 `SetActive` 语句，按组件序列化引用定位对象。遇到分支、重复赋值或缺失对象时停止。主光优先取有效的 `RenderSettings.m_Sun`，其次取最亮的唯一活动方向光。纯烘焙灯保留在来源记录中。混合与实时灯按 Unity 类型、作用范围、锥角和颜色空间输出。

`QualitySettings` 的当前质量档决定渲染管线资源。无覆盖时读取 `GraphicsSettings` 的管线引用。来源记录包含质量配置摘要、主光阴影设置、渲染器投射模式与接收标记。覆盖镜像父级、时段互斥、灯型、启动状态和非法输入的夹具见 [test_unity_light_sources.py](../../../tests/importers/unity/test_unity_light_sources.py)。

## 原生风格化材质

`unity_stylized_toon` 按 lilToon 功能开关生成 [原生材质](../../../docs/runtime/stylized-toon-material.md)。原始记录保留全部颜色、数值、非空纹理和 UV 变换。渲染控制只启用源材质打开的功能。独立材质与 glTF 各自建立纹理索引，复制到组合模型时一并重映射。报告列出已映射字段与原生通道尚未消费的贴图。

透明混合、自发光和烘焙绘制按原生通道互斥规则处理。烘焙绘制使用由来源标识派生的独立材质，对同一来源的动态绘制保留风格化分支。超出原生取值范围的来源保留原值并记录回退原因。

## 本地目录权限

`uiPresentation.account.catalogAccess` 设为 `all` 时，已编入本地包的装饰、窗景、环境声、离席点心和手动剧情回放可以直接选择。活动分组可主动开启，章节仍需包含可演出的内容。自动问候、教学、定时事件与工作累计沿用各自的触发条件。

固定房间包采用 `all`。省略此项或设为 `progression` 时按主表条件检查。权限属于项目配置，打开旧档沿用其等级、工时、点数、实际购买、读档位置和已读标记。换装及偏好按原有接口写档。

## 固定包的材质刷新

运行时配置打开 `refreshBoundMaterials` 且采用 Unity 来源材质时，`augment_package.py` 根据场景渲染器的 `m_Materials` 重建独立材质、内嵌 glTF 材质和烘焙变体。装饰模板按引用补入同一清单。组合模型保留原有几何、蒙皮、动画和烘焙 UV。网格的投影开关取自每个渲染器。

导入器在写入前校验来源标识、已登记的文件摘要、图像身份及 UV 变换。材质输入发生变化时重新解析。几何或 UV 变化需要完整导入。`--materials-only` 供大型场景分步装配使用，执行后仍需运行完整装配以发布关卡、装扮和索引。来源清单见 `unity-import.json` 的 `sourceMaterials`。
