# Unity 导入器

## 编辑器向导与运行库

[Unity 导入向导](../../../src/plugins/unity_import/README.md)调用 [wizard.py](wizard.py)。
扫描仅读取工程和资产，结果按场景、材质、动画及界面分组。
编译入口与命令行共用 [compile.py](compile.py) 的选项和发布流程。

[公共运行库](../../../assets_public/importers/unity/runtime/README.md)提供运行期脚本。
[脚本定位](unity_runtime_files.py)按编译器所在目录解析资源。
装配缓存记录全部脚本的摘要。工程内的挂载名和脚本组合次序保持稳定。
独立检查可使用 [Lua 回归入口](../../../tests/importers/unity/check_runtime.py)。

## lilToon 材质

导入器沿 `Material.m_Shader` 的 GUID 查找 ShaderLab 声明。普通版、隐藏裁剪版、透明版及其组合变体按声明选择渲染通道。变体先读取父材质，再依次应用子材质的覆盖与清空操作。声明、材质和贴图都参与依赖摘要计算。

每个识别出的材质把序列化参数写入 glTF 与独立材质的 `extras.unityLilToon`，格式版本为 1。四类字段保留源精度和名称。

| 字段 | 内容 |
| --- | --- |
| `floats`、`integers` | 浮点参数、开关和整型标记，包括关闭功能的配置 |
| `colors` | RGBA 四通道，保留 HDR、负值和透明度 |
| `textures` | 非空贴图的 GUID、文件 ID、工程相对路径、Unity 原始缩放与偏移、当前文档的纹理索引 |
| `shader` | ShaderLab 声明名及源资产标识 |

同一材质内相同的贴图引用共用图像。各槽位独立保留 UV。表面基础色与主贴图取自 `_Color` 和 `_MainTex`。

导入报告的 `profile.matchedBy` 记录识别结果，`textureSlots` 列出非空槽位。源属性的保留范围与原生渲染支持范围分别核对。其他着色器继续使用既有属性映射。

重复字段、非有限数值、循环继承和无法解析的贴图会使导入停止。独立夹具见 [test_unity_liltoon.py](../../../tests/importers/unity/test_unity_liltoon.py)。

## 材质贴图采样

材质贴图按引用读取 `TextureImporter` 的 `mipmaps` 和 `textureSettings`。内嵌 `Texture2D` 读取 `m_MipCount` 和 `m_TextureSettings`。导入器把采样策略写入图像旁的 `.azmeta` 文件，glTF 与独立材质引用同一份图像。贴图的颜色空间仍由材质槽位和源纹理决定。

| Unity 参数 | 运行时行为 |
| --- | --- |
| `enableMipMap`、`m_MipCount` | 关闭多级贴图或只有一级时采样原始分辨率。启用时根据导出的基础图生成多级贴图 |
| `filterMode` | 点采样使用最近纹素，双线性使用单级线性过滤，三线性在线性过滤的相邻两级之间插值 |
| `wrapU`、`wrapV`、`wrapMode` | 两轴独立设置重复、钳制或镜像寻址。缺少轴向参数时读取统一寻址方式 |
| `aniso`、`mipBias` | 各向异性关闭对应倍率 1。多级偏移按原值传递 |

相同图像采用不同采样策略时分别分配资产标识。同一策略重复使用原有标识。只有颜色空间而无采样设置的图像沿用运行时默认采样。带专用查表或覆盖规则的旧材质配置继续由对应材质通道管理。

基础材质刷新时将采样选项写入 `sourceMaterials.samplers`。完整装配时，静态皮肤和动态装备共用材质的图像索引。仅由换装引用的图像记录在 `sourceMaterials.variantSamplers` 中。底色和自发光可以共享像素数据并分别设置采样方式。

分阶段导入以完整装配和最终登记的依赖清单为准。写入前核对原始贴图、元数据与已发布文件的摘要，保留其他图像设置。采样参数超出引擎支持范围或发布文件有本地改动时，导入器报告具体字段或路径。

## Volume 与 Beautify

导入器沿场景的 `sharedProfile` 解析独立或内嵌组件。脚本类型按程序集与 MonoScript 文件 ID、完整类标识或脚本命名空间识别。报告的 `effects` 同时保留组件来源、完整参数和启用的覆盖项。

全局 Volume 按优先级与权重混合。局部 Volume 沿用原生空间后期栈。

| Unity 输入 | 原生控制 |
| --- | --- |
| `bloomIntensity`、`bloomThreshold`、`bloomSpread` | 启用 Bloom 后，未覆盖的阈值和散射率取组件默认值 0.75 和 0.5。线性工程对阈值取平方，快速模式按源效果加倍强度。散射由源范围映射至 0.05 至 0.95 |
| `turboMode`、`bloomResolution` | 在启用 `sourceLighting` 的项目中，普通模式逐级缩小二倍，最多六层。快速模式逐级缩小四倍，最多四层。分辨率档位默认为 1，范围为 1 至 10，按 Volume 优先级逐次插值取整。首层宽度在 512 与输入宽度之间按档位的十分之一插值，向下对齐至四像素 |
| `vignettingOuterRing`、`vignettingInnerRing`、`vignettingColor` | 居中、等比、黑色的暗角按源平方距离换算为双倍 UV 半径，透明度取混合后的 Alpha。场景线性通道按距离平方在内外半径间插值。异形、偏心、彩色、贴图、眨眼、淡出或多重遮罩保留源记录并告警 |
| `brightness`、`contrast`、`saturate` | 亮度倍率按以 2 为底的对数换算为曝光 EV。线性工程的对比度增量除以 2.2。`saturate` 对应零值中性的 `vibrance`，URP 的 `saturation` 独立生效 |
| `tintColor` | 先按 Volume 权重混合四通道，再按材质色彩空间解码，使用 Alpha 混合单位倍率与 RGB。结果送入 `sceneTint`，色阶增益保留在 `tint` |
| `tonemap` | Linear 关闭曲线，ACES 启用曲线并应用前置曝光 |
| URP `LiftGammaGain` | 分通道提升、伽马和增益，增益计入原生色调乘数 |

关闭的覆盖项保留在来源记录中。ACES Fitted、AGX 和非单位曲线后亮度需要对应的原生控制，当前写入诊断。

输入超出源参数范围时导入停止。换算结果超过原生上限时写入诊断并按上限输出。独立夹具见 [test_unity_volume_effects.py](../../../tests/importers/unity/test_unity_volume_effects.py)。

## 场景光源与投影

`SceneLights` 从场景的 Light、Transform 与渲染器生成世界空间记录。光线沿 Unity 局部正 Z 轴传播，转换到引擎后按父子旋转合成方向。位置使用完整世界矩阵。方向与位置分别计算，避免父物体的镜像或非均匀缩放扭曲光线。

场景启用状态由时段根节点、父级开关和组件开关共同决定。可选启动脚本支持无条件的 `Awake` 字面量 `SetActive` 语句，按组件序列化引用定位对象。遇到分支、重复赋值或缺失对象时停止。

主光优先取有效的 `RenderSettings.m_Sun`，其次取最亮的唯一活动方向光。纯烘焙灯保留在来源记录中。混合与实时灯按 Unity 类型、作用范围、锥角和颜色空间输出。

`QualitySettings` 的当前质量档决定渲染管线资源。无覆盖时读取 `GraphicsSettings` 的管线引用。来源记录包含质量配置摘要、主光阴影设置、渲染器投射模式与接收标记。覆盖镜像父级、时段互斥、灯型、启动状态和非法输入的夹具见 [test_unity_light_sources.py](../../../tests/importers/unity/test_unity_light_sources.py)。

关卡的 `renderSettings.shadowCascadeFractions` 保存源管线中有效的两级与四级分界。独立关卡与常驻时段共用同一份比例。各时段在 `lightingScenario.renderSettings.shadowFilter` 指定主光过滤方式。硬阴影采用最近点，软阴影优先取当前灯的 `m_SoftShadowQuality`，值为 0 时读取 URP 质量档。

`sourceLighting.shadowProjection` 分别记录 `spots` 和 `points`。灯光与同对象的 `UniversalAdditionalLightData` 决定投影分辨率、偏置来源和过滤质量。偏置按源投影视锥与阴影图宽度换算为米，过滤半径按[原生局部光阴影](../../../docs/runtime/local-light-shadows.md)的单面尺寸换算。

近裁面取 `m_Shadows.m_NearPlane`。点光每盏占一页，六个面共用光源的深度偏置，法向偏置为零。

投影换算遵循 URP `ShadowUtils.GetShadowBias`、`AdditionalLightsShadowCasterPass.GetPointLightShadowFrustumFovBiasInDegrees` 的角度与分辨率约定。核对版本为 Unity 2022.3.62f2，来源为工程随附的 `Unity.RenderPipelines.Universal.Runtime.dll`，SHA-256 为 `7279d98cc0b183a0ef1fbab8e87200b54a87ac1c7831e95235152e86483819ce`。导入过程仅读取序列化光源与管线配置。

`recordOnly` 记录非单位强度、特殊分层、随时段变化的投影配置和同一时段超过八页等原因。重装时按先前记录核对组件归属。相关夹具见 [test_unity_shadow_projection.py](../../../tests/importers/unity/test_unity_shadow_projection.py) 和 [test_unity_source_scenarios.py](../../../tests/importers/unity/test_unity_source_scenarios.py)。

## 原生风格化材质

`unity_stylized_toon` 按 lilToon 功能开关生成 [原生材质](../../../docs/runtime/stylized-toon-material.md)。原始记录保留全部颜色、数值、非空纹理和 UV 变换。渲染控制只启用源材质打开的功能。

独立材质与 glTF 各自建立纹理索引，复制到组合模型时一并重映射。报告列出已映射字段与原生通道尚未消费的贴图。

`_UseMatCap` 启用首层材质捕获。没有指定图像时，`matcapEnabled` 让原生材质使用 ShaderLab 的白色缺省贴图。`_MatCapEnableLighting` 与 `_MatCapMainStrength` 各自控制光照与主色贡献。

阴影分支保留 `_ShadowPostAO` 与 `_BackfaceForceShadow`。反射分支分别读取 `_ApplySpecular` 和 `_ApplyReflection`，支持只开高光或只开环境反射。

`_AAStrength` 以原值控制色阶过渡的导数倍率。显式零值关闭导数扩展，缺省时沿用原生默认行为。`_RimBackfaceMask` 和 `_BacklightBackfaceMask` 分别跟随边缘光与逆光的启用状态，独立控制各自的背面贡献。

原生风格化分支保留可共用的自发光和烘焙漫反射。自发光与描边纹理、光照贴图与边缘阴影遮罩分别共用资源槽。遇到槽位冲突、透明混合或原生范围外的颜色时保留源参数，按绘制选取可用分支。烘焙材质需要独立变体时使用从来源标识派生的资源标识。

### 渲染器自发光动画

单层单状态的 Animator 可为同物件的独立单槽渲染器提供颜色曲线。
编译器从默认状态读取 `material._EmissionColor` 的三个颜色通道。
带过渡、可变速率或非零起点的控制器沿用静态材质。

编译器按源关键帧的时间并集合并曲线，保留三次插值的切线和首尾停留。
原生 [自发光颜色动画](../../../docs/runtime/stylized-toon-material.md#自发光颜色动画) 按呈现时钟在 sRGB 空间采样。
换装继承目标渲染器的曲线，沿用各自的贴图和混合强度。
共享原材质的其他渲染器保持独立。

`runtimeAdapters.materialTracks` 记录实例、基础材质、片段与派生材质的对应关系。
带权切线、动态透明度或超出原生范围的曲线保留静态材质并记录原因。
[合成夹具](../../../tests/importers/unity/test_unity_emission_animation.py) 覆盖实例隔离、换装与重新装配。

### 附加光的受影规则

`unity_toon_lighting` 从材质引用的 ShaderLab 正向通道或相邻 `UsePass` 声明解析 URP 头文件。各着色模型须指向相同实现。只有 `lilGetAdditionalLights` 的颜色和方向累加都使用双参数取光及距离衰减时，才写入 `receiveLocalShadows=false`。此开关保留点光、聚光、主光受影和投影体。

声明缺失、通道不一致或光照公式不匹配时沿用原生默认行为。导入报告保留 `additionalLights` 的通道和函数来源。独立夹具见 [test_unity_toon_lighting.py](../../../tests/importers/unity/test_unity_toon_lighting.py)。

## 本地目录权限

`uiPresentation.account.catalogAccess` 设为 `all` 时，已编入本地包的装饰、窗景、环境声、离席点心和手动剧情回放可以直接选择。活动分组可主动开启，章节仍需包含可演出的内容。自动问候、教学、定时事件与工作累计沿用各自的触发条件。

固定房间包采用 `all`。省略此项或设为 `progression` 时按主表条件检查。权限属于项目配置，打开旧档沿用其等级、工时、点数、实际购买、读档位置和已读标记。换装及偏好按原有接口写档。

## 人形动作的身体重心

Unity 的 [HumanPose](https://docs.unity3d.com/cn/6000.0/ScriptReference/HumanPoseHandler.SetHumanPose.html) 用角色尺度归一化身体重心。
`unity_humanoid.py` 按 Avatar 骨轴的 `m_Length` 和 `m_PostQ` 计算骨段中点，依次应用关节缩放、姿态和层级变换，再按 `m_HumanBoneMass` 加权。
缺少长度或长度为零时，质量点位于关节原点。缺少有效质量时使用髋部位置。
骨段中点是重心近似。手脚目标保留源轨道，由后续动画系统决定是否启用逆向运动学。

重编人形动画时将源片段与 Avatar 一起导入。单独刷新材质会保留已有骨骼轨迹。
合成夹具见[人形重心测试](../../../tests/importers/unity/test_unity_body_mass.py)。

## 剧情配套动画

每段演出首次直接播放配套节点的动画时，运行时按节点记录此前的状态名。演出关闭、问候或告别接管时，仍停在演出动作的节点回到记录的状态。相同状态保留播放进度。触发器驱动的联动、临时道具显隐与桌面布局使用各自的控制逻辑。

## 活动中的配套道具

`unity_activity_pairs` 读取候选动作中的条件分支，沿已声明的 `eventAnimators[].via` 引用解析无参数转发、双状态枚举和时钟。选择器返回的两项动作均需能解析到注册状态、超时时间和唯一的道具事件。初始姿态来自枚举零值，等待区间按控制器最后生效的赋值和计时方法换算为秒。

`cycle.alternating` 随休息活动到期参与原有的概率判断。满足条件的道具先于普通随机动作处理。配套 Animator 收到片段事件后，运行时再更新道具状态和冷却时间。

未触发事件的中断保留原状态。计时使用运行会话内的活动时钟。合成夹具见 [双状态道具](../../../tests/importers/unity/test_unity_activity_pairs.py)，实际动画图回放见 [活动循环](../../../tests/importers/unity/replay_activity_cycle.lua)。

`eventAnimators[].initialPose` 可指定双状态道具的即刻复位方法和枚举状态。编译器核对 `Animator.Play` 目标、片段事件与控制器入口，沿零时长过渡采样非循环动作的终帧。后续动作从另一方向开始，冷却由原事件更新。省略此项时沿用控制器初态和枚举零值。

固定包以 `ImmediateTidyingAnimation` 的 `Open` 分支匹配参考图的开窗构图，窗框与玻璃共享动画时刻。合成夹具见 [道具初始姿态](../../../tests/importers/unity/test_unity_companion_pose.py)。

## 固定包的材质刷新

运行时配置打开 `refreshBoundMaterials` 且采用 Unity 来源材质时，`augment_package.py` 根据场景渲染器的 `m_Materials` 重建独立材质、内嵌 glTF 材质和烘焙变体。装饰模板按引用补入同一清单。组合模型保留原有几何、蒙皮、动画和烘焙 UV。网格的投影开关取自每个渲染器。

导入器在写入前校验来源标识、已登记的文件摘要、图像身份及 UV 变换。材质输入发生变化时重新解析。几何或 UV 变化需要完整导入。

`--materials-only` 供大型场景分步装配使用，执行后仍需运行完整装配以发布关卡、装扮和索引。来源清单见 `unity-import.json` 的 `sourceMaterials`。

带骨架的模型按 Unity 变换文件标识重建节点索引，校验节点名称、子节点顺序和渲染器归属。
编译器把 `m_ProbeAnchor` 写入使用光照探针的原生卡通材质槽。独立材质文档保持可复用。骨架层级变化时需要重新导入几何。

## 按时段生成光照与后期

在运行时配置中设置 `sourceMaterials: true` 和 `sourceLighting.schemaVersion: 1`。每组场景的变体名、根节点、烘焙记录和控制器引用由导入结果提供。`activationSources` 可列出平台初始化脚本，`weatherEnum` 指向序列化天气键所属的 C# 枚举。预览工具使用的材质清单、灯组选择器和接收器列表在读取生产配置时移除。

- `unity_source_scenarios` 在各时段根节点下选择启用的方向光与局部灯，按 URP 质量档映射主光阴影分辨率、过滤和阴影距离。按源渲染器保留投影开关、平台显隐和转场待机状态。组合模型的动画节点由装备系统管理。
- `LightingDataAsset` 提供烘焙记录与探针来源。光照切换组件的 `sceneLightingData` 提供各时段的光照贴图、渲染器索引与环境光。固定包复用时逐项核对烘焙布局，按源探针拓扑和各时段的球谐系数重新生成辐照度网格。

  装配时按场景资源路径与文件标识关联环境记录、关卡中的烘焙目录与导入清单。
  三处共用同一组网格和采样参数。混用多套拓扑、探针数量不一致或旧网格失去来源时停止装配。渲染器与贴图的绑定布局发生变化后需要重新导入几何。
- `unity_source_atmosphere` 依据天气键解析大气配置与天气效果。配置可用时，`unity_atmosphere_profile` 用原始时刻或太阳高度修正时刻采样常量、渐变和曲线。缺少可用时刻或属性时沿用场景快照。

  审计字段 `sampleTime` 和 `sampled` 记录采样依据。环境光和云色分别应用一次天气滤色。
- 星光、银河、散射、云形和五段雾色使用同一时刻采样。Unity 渐变的颜色与透明度分别使用 `ctime` 和 `atime`，各自只读取有效键。雾色的后四个距离来自 `fogStart1` 至 `fogStart4`。基础大气属性与天气覆盖独立保留。
- `unity_atmosphere_maps` 沿天空、云层和雾的渲染器读取材质与 ShaderLab 声明。COZY 桌面材质按大气配置、场景组件、材质贴图槽的顺序解析引用。共享解析器 `unity_shaderlab` 为星图、云图、雾扰动图和物体材质读取一致的导入色彩空间。

  大气和天气组件驱动时段参数。云层裁剪优先读取材质的 `_ClippingThreshold`，缺失时检查启用的 `_AlphaCutoff`。
- `unity_sky_projection` 分别沿天空和云层的 `MeshFilter` 读取网格，按世界变换和第一套纹理坐标求取穹顶中心、半径与旋转。天顶与赤道环决定投影，报告记录样本数和上半球 UV 残差。无法用立体投影表达的网格保留角度采样并报告 `unsupported-sky-projection`。
- 关卡的 `renderSettings.skyMaterial` 保存一套按内容摘要去重的图像。各时段用 `sky.material` 分别声明星光、积云光学覆盖量、云色过滤和雾色。云层高光沿太阳轨迹计算，室内主光来自场景灯。
- COZY 桌面雾层按切换完成时的天气状态计算。每个时段从天气组件的 `defaultClouds` 读取基础密度，按原顺序累加启用的 `fogDensity` 增量。每项乘以 `transitionTimeModifier` 在 1 处的曲线值，累加后限制在 0 至 5。
  `fog.intensity` 使用合成密度，`fog.density` 使用合成密度与该时刻大气倍率的乘积。`sourceLighting.scenarios` 中的 `atmosphere.fogComposition` 记录来源、曲线权重、逐项结果和最终输入。未绑定默认云配置时使用场景的天气快照，跳过增量。已绑定的基础值或启用的增量曲线缺失时停止导入。

  天空背景与环境光分别应用亮度。天空渐变的原始顶色权重为 `1 − pow(径向距离平方的归一值, 指数)`。指数为零时两端均取地平线色，`constantGradient` 保留源指数与两端原色。
- 共用图集的时段须引用同一组图像。遇到图像集不一致、雾色距离逆序或用户另行编辑了已发布的天空材质，导入器停止替换并报告原因。普通天空和窗景的独立参数沿用原有范围。字段见[天空材质](../../../docs/runtime/sky-material.md)，独立夹具见 [test_unity_sky_material.py](../../../tests/importers/unity/test_unity_sky_material.py)。
- 各时段的主相机提供抗锯齿模式。活动渲染器的 `renderPassEvent` 早于 550 且全局 Beautify 为线性时，启用 `sceneLinearGrade`，按相对色度、滤色、对比度、亮度、暗角、URP 色阶的顺序处理。`camera.contrastBeforeGrade` 记录选择结果。

  空间叠层、顺序不明或非线性曲线沿用常规显示通道。参见[场景线性调色](../../../docs/runtime/lighting-scenarios.md#场景线性调色)。
- 每个时段单独合成全局 Volume，保留 Beautify 的参数、开关与覆盖状态。未激活的效果恢复中性值。原生色调映射、天空与散射的视觉等价性需通过实拍判断。
- 开启泛光的时段共用项目级金字塔。导入器从混合后的有效开关和分辨率生成 `render.bloomPyramidLevels`、`render.bloomReconstruction` 和 `render.bloomResolution`。各时段的强度、阈值和扩散率仍由各自的场景参数控制。运行要求见[逐级重建](../../../docs/runtime/render-quality.md#逐级重建)。
- 多个时段请求不同的金字塔时，导入器记录警告并采用归一化广域滤波。自定义权重、替代模糊、抗闪烁、保守阈值、排除图层和额外降采样也采用此规则。仅有权重槽的旧组件使用连续槽数作为归一化层数上限。组件的完整覆盖信息保留在 `sourceLighting.scenarios` 的 `volumes` 中。

独立窗景与时段组同时包含同名静态贴片时，编译器核对原始网格、材质槽顺序及世界矩阵。仅在存在唯一匹配的独立窗景时，由该窗景控制重合贴片。`runtimeAdapters.scenery.imageOwners` 记录时段、窗景和两个源渲染器。不同位置、不同材质及蒙皮物件分别保留。

`unity-import.json` 的 `sourceLighting` 记录来源、平台开关、烘焙索引、Volume 和逐时段显隐。独立关卡与常驻切换共用同一份编译结果。合成场景测试见 [test_unity_source_scenarios.py](../../../tests/importers/unity/test_unity_source_scenarios.py)。

大型固定包可在完整装配命令附加 `--defer-inventory`。装配成功后清单标记为 `inventoryPending`，使用相同的位置参数执行 `--finish-inventory`，按项目标识登记产物与摘要，再执行完整性校验并启动。普通导入一次完成装配与登记。

### 已编译的天空与环境程序

当星图和银河的平铺系数或环境材质的光照算法保存在 D3D11 程序中时，可在 `sourceLighting.shaderBundle` 指定 `Assets/` 下的 UnityFS 资源包。此项使用 Windows 系统的 `d3dcompiler_47.dll`，导入环境执行 `python -m pip install UnityPy==1.26.2 lz4==4.4.5`。未指定资源包时使用原有依赖。

单独的只读进程按 ShaderLab 声明解析 Unity 的着色器对象，读取默认像素变体与绑定表，追踪星图和银河各色层的采样坐标。四个系数由贴图名称、颜色常量和指令操作数确定。支持单段 D3D11 像素程序。缺失绑定、变体分歧或输入越界会使显式请求的导入停止。

报告的 `skyLayers.skyMesh.program` 保存源文件、对象摘要、变体索引和数值。运行包只消费这些数值，不携带编译器依赖或字节码。独立夹具见 [test_unity_sky_program.py](../../../tests/importers/unity/test_unity_sky_program.py)。

环境材质由 `unity_environment_program` 联合检查默认顶点和片元变体。带有主光控制量的 Shader Graph 只有在采样坐标、颜色来源、主光运算和裁剪同时吻合时才生成 `environmentUnlit`。其余材质沿用常规导入。当前支持两种表达式。

- 顶点着色表面使用 UV0 底图、顶点色、白色与归一化主光的插值和 `_Color` 向量。按原程序阈值裁剪底图透明度，独立叠加 `_Emission` 纹理。
- 有序裁剪表面使用 UV0 底图和主光与其单位向量的插值。线性倍率取自两支运算的共同常数，裁剪检查 4 × 4 Bayer 表及索引，再从 `_Fade` 读取透明度倍率。

`materials[].profile.program` 记录资源包、着色器名称、对象摘要、变体和输入符号。`unityImportProperties` 保留未参与运算的序列化属性。刷新材质时核对程序包路径与内容摘要。独立夹具见 [test_unity_environment_program.py](../../../tests/importers/unity/test_unity_environment_program.py)。

## 窗景材质与装备重建

`uiPresentation.scenery.sourceSurfaces` 只指定着色器和坐标约定。导入器从已核对摘要的 `window-sources.json` 逐材质生成折射玻璃和光带，再调用原生窗景发布接口。空材质槽不创建绘制，缺少实际引用的条目会中止装配。

- 玻璃沿用材质的两张高度图、两层速度、平铺、摆动和折射强度。透明度依次读取 `_Opacity`、`_BaseColor.a`、`_Color.a`。写入折射通道时以上限 `contribution` 保留背景采样。源图未声明次层系数时按单位权重使用第二张高度图。
- 光带保留源 HDR 颜色、噪声、曲线与 `_TimeScale`。源图提供 `_PhaseSpeeds` 时保留三个相对速率，否则三个通道沿用同一时钟。原生折射和光带是对恢复工程公开属性的转换，缺失的节点网络无法逐项复原。映射结果见 `runtimeAdapters.scenery.sourceSurfaces`。
- 切换平台后，已生成但本次未选用的装备模型和动画图从各自的源文件重新生成，保留原有资源标识。激活的装备按当前装配结果发布。
- 静态替换件从原始渲染器的网格读取投影开关。允许投影和关闭投影的实例分别登记，避免多个渲染器引用同一几何时互相影响。动画替换件沿用绑定关节的材质槽和图元投影开关。
