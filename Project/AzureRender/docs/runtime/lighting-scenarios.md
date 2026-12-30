# 关卡光照与窗外天空

透视相机可直接在程序化背景中绘制云层和星空。
角色渲染器和独立天空通道共用同一组世界方向采样。
[天空材质](sky-material.md)为关卡提供贴图星光、分层云、散射和背景距离雾。
需要云体内部散射或海面反射时，使用[大气和体积云](../architecture/environment-features.md)。

## 天空层

在关卡节点上挂载版本 1 的 `azure.sky-layer`。
按场景节点顺序使用第一个启用的组件。
天空的底色、亮度和朝向取自渲染设置。
正交视图、纯色背景、外部环境图和摄影棚背景沿用各自的采样方式。

| 字段 | 取值 | 含义 |
| --- | --- | --- |
| `enabled` | 布尔值 | 控制本层参与选取 |
| `cloudCoverage` | 0 至 1 | 积云覆盖率，0 表示关闭积云 |
| `cloudBankHeight`、`cloudBankVariation`、`cloudBankOpacity` | 各 0 至 1 | 地平线云带的相对高度、轮廓起伏和不透明度。高度默认 0，关闭云带 |
| `starIntensity` | 0 至 8 | 星光的线性强度，0 表示关闭 |
| `backgroundScale` | 0 至 16 | 可见天空的线性亮度倍率，默认 1。覆盖云层、星空与天气效果 |
| `horizon` | −0.75 至 0.75 | 地平线仰角的正弦，负值降低云带 |
| `cloudDepth`、`cloudSoftness` | 0 至 1、0.25 至 6 | 远近云层的混合强度、云缘宽度倍率 |
| `starClustering`、`starDensity` | 0 至 1、0 至 3 | 星群集中度、星点密度。密度为 0 时关闭星空 |
| `gradientMix` | 0 至 1 | 自定义天色的混合权重 |
| `zenithColor`、`horizonColor` | 线性 RGB，各通道 0 至 8 | 天顶和地平线的渐变端点 |
| `cloudLighting` | 0 至 1 | 云层受光混合权重，默认 0，取 1 时使用场景提供的线性颜色 |
| `cloudColor`、`cloudHighlightColor` | 线性 RGB，各通道 0 至 64 | 云体颜色与朝向光源的云缘辐亮度 |
| `highAltitudeCloudColor`、`hazeColor` | 线性 RGB，各通道 0 至 64 | 高空薄云和地平线薄雾颜色 |
| `cloudLightDirection` | 三维方向，各分量 −1 至 1 | 从光源射向场景。时段配置默认沿用归一化的主光方向 |
| `cloudSunHighlightFalloff` | 0.1 至 256 | 向光亮边的衰减指数，默认 16。指数越大，散射范围越集中 |
| `aurora`、`cityLights` | 各 0 至 4 | 极光幕和远处城市的强度 |
| `particleKind` | 整数 0 至 6 | 依次为关闭、雨丝、雪花、花瓣、上升光点、气泡和烟花 |
| `particleDensity`、`particleSize` | 0 至 1、0.25 至 3 | 格点填充率和尺寸倍率。烟花使用填充率调节火花强度 |
| `particleSpeed`、`wind` | 0 至 4、−2 至 2 | 粒子与极光动画速率、粒子横向风速。速率 0 保持静止 |
| `particleTint` | 线性 RGB，各通道 0 至 4 | 粒子色彩倍率 |
| `seed` | 整数 0 至 4095 | 窗景分布种子 |

相机平移和帧号不参与噪声采样。云带和星点的经度采样均首尾相接。

地平线云带与积云分别合成。云带在地平线下方渐隐，较高画质档位增加后排云头与细节噪声。
启用受光后，太阳高度控制天空散射和星光可见度。接近日落时，低角度散射采用云缘辐射的色相，太阳落下后逐渐显露星群。
Unity 来源提供 `modifiedDayPercentage` 与 `sunDirection` 时，导入器结合 `sunPitch` 计算天空光线方向。缺少日轨数据时使用场景主光。
室内阴影始终使用场景主光。天气模块的 `borderHeight`、`borderVariation` 与 `borderEffect` 分别控制云带，`cumulus` 控制积云覆盖率。
星空由亮星和细星组成。细星按世界方向形成疏密不同的星群。
各层星点按像素覆盖范围滤波，叠加后先压低重合处的峰值，再应用 `starIntensity`。

天空沿地平线生成云带，两排尺度不同的弧面组成云沿。
云量较高时，云带逐渐过渡为漫射云幕。云层在星光之后合成。
背景与网格共用曝光、辉光和调色。
云体、亮边和高层云的亮度在泛光提取前保留。主光照向观察者时，地平线薄雾和云缘产生前向散射。
源工程独立设置环境探针倍率时，可通过 `backgroundScale` 抵消这部分增益，保持可见天空的原始亮度。
天空层不修改环境反射贴图和烘焙数据。

粒子按视口宽高比在背景通道内计算。雨丝随风偏斜，花瓣绕自身旋转。
屏幕空间粒子可透过透明玻璃观察。窗格及室内不透明物体按深度遮挡背景。
建筑剪影、星群和极光使用世界方向。几何物体使用独立的渲染节点。
动画取模拟呈现时间，缺省时取帧时间。
主机按 256 个动画秒折返相位，粒子格点以整周期移动。
模拟不保存跨帧纹理。地面积水、雪面堆积、碰撞和室内降水需由独立系统提供。

| 启动档位 `render.qualityTier` | 粒子层数上限 | 细节 |
| --- | ---: | --- |
| 0 | 1 | 远处云带、两层基础星点、单层城市 |
| 1 | 2 | 增加近处云脊、细星、城市纵深和极光细丝 |
| 2 或沿用项目设置的 −1 | 3 | 增加高空薄云和第二组细星 |

运行报告的 `renderQuality.skyDetailTier` 给出实际档位。
云层纵深、星点加密和天气特效各自按数据启用。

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
      {"id": "reading-light", "enabled": true, "intensity": 0.4, "colorTemperature": 3300,
       "radius": 0.9, "falloff": "inverse-square", "specularScale": 0.3}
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
- `characterFill` 是角色专用的方向补光。
  方向、颜色、色温和强度沿用主光字段。
  接收范围由材质的角色分类决定，室内表面继续接收场景光。
- `sky` 选择程序化背景。颜色各通道取 0 至 1，亮度取 0 至 32。
  `intensity` 参与天空照明与环境反射计算。背景绘制时再乘 `backgroundScale`。
  例如由 1 降到 0.5 时，将 `backgroundScale` 从 1 设为 2 可维持背景的线性亮度。
  `replaceNodes` 显式停用旧背景网格。重复标识和无效引用会阻止加载。
  窗框和透明玻璃保留自身几何与材质。
- `irradianceIntensity` 为时段的可选探针辐照度强度，取 0 至 16。
  关卡需声明 `irradianceVolume`。该值覆盖当前帧的 `irradianceVolume.intensity`。
  它保留原有网格、启用状态、采样策略和激活条件。省略该字段的时段使用关卡原值。
- `interiorLights` 按灯光标识调整启用状态、颜色和强度。
  颜色与色温沿用主光的优先级。`radius` 是局部灯的作用半径，单位为米。
  `falloff` 沿用灯具的距离衰减模型。
  可选 `legacy`、`range-power`、`smooth-inverse-square` 和 `inverse-square`。
  点光源和聚光灯可用 `inverse-square` 表现近处光斑。
  `range-power` 使用 `falloffExponent` 调整衰减曲线。
  `specularScale` 独立调节镜面反射。省略的字段取自关卡灯具。
  缺少目标时记录诊断。重复标识会阻止加载。
- `renderSettings` 复用关卡的曝光、阴影距离、滤波半径和后期控制。
  可选整数 `shadowFilter` 为本视图选择主光采样方式，沿用设备配置中的编号。0 使用接触硬化，1 使用最近点，2 使用双线性，3、4、5 分别使用宽度为 3、5、7 的帐篷滤波。
  省略字段时继承关卡与设备设置。切换采样方式保留原有图集尺寸与级联数量，只有接触硬化需要深度范围计算。
  `toneMapping` 控制映射开关，`toneCurve` 可选 `aces` 或 `neutral`。中性曲线保留中间调，平滑压缩亮部。
  时段可分别设置 `bloomThreshold`、`bloomStrength` 与 `bloomScatter`。场景使用线性输出时保留曲线选择，启用映射后生效。
  支持 `faceSoftness` 和版本 1 的 `nprLighting`。
  相机、管线和资产引用由关卡负责。

Unity 导入配置将各组参数存放在 `lightingScenarios` 中。
键名与对应烘焙名称一致。编译器写入版本号和 `preset`。
独立关卡保留各自的光照贴图与辐照度绑定。

## 场景线性调色

在关卡或光照方案的 `renderSettings` 中启用 `sceneLinearGrade`。体积组件使用 `azure.volume.color-grading` 的 `sceneLinear`。
`sceneTint` 是调色前的线性 RGB 倍率，各分量范围为 0 至 4，默认全为 1。
`tint` 是色阶增益。亮度换算为以 2 为底的曝光级数。
该路径对应先执行场景特效、再按相机体积处理色阶的顺序。

1. 处理镜头色散。主视口加入 HDR 泛光。金字塔的首层逐通道取亮部，后续层按视口选择滤波范围。
   后续层对每个双线性采样点按阈值提取前的峰值加权，减少孤立高亮点对暗区的影响。
   金字塔不可用时采用相同阈值规则的 3 × 3 局部提取。
2. 应用白平衡与相对色度。色度权重为 `vibrance` 乘以 1 减去钳制至 0 至 1 的通道极差。
   每个通道乘以 `1 + 权重 × (通道值 − 亮度)`。亮度系数为 0.299、0.587、0.114。
3. 乘 `sceneTint`，围绕 0.5 调节 `contrast`，再应用曝光。按屏幕中心到边中点为 1 的归一化半径计算暗角。
   内外半径之间按距离平方线性插值。
4. 将低于黑位的通道归零，再应用 `tint`、`gradeLift`、`gradeGamma` 和饱和度。
   对于零输入，各通道在饱和度处理前的值为 `max(0, gradeLift)^(1 / gradeGamma)`。
   高于 1 的线性辐射保留到显示转换。
5. 处理显示曲线、查找表与覆盖率。描边和空间处理继续使用原有输出通道。界面独立合成。

[着色计算](../../shaders/scene_grade.glsl)和[显示转换](../../shaders/scene_display.glsl)由主视口和纹理相机共用。
主视口的[场景调色通道](../../src/render/features/color_grading/SceneLinearPass.cpp)按需建立。
亮度、对比度和暗角均以单独参数提供。已把对比度合入增益与暗部的资产需先还原相应色阶。
缺省的 `sceneLinearGrade` 为 `false`，使用以下显示调色约定。

## 自适应饱和度与 Unity 后期

`vibrance` 控制场景线性空间的色度增减，范围为 −2 至 3，默认值 0。正值优先增强低饱和颜色，负值降低色度，−2 输出灰度。
白平衡先作用于曝光后的输入。`saturation` 独立控制显示空间的饱和度倍率，范围为 0 至 2，默认值 1。
局部体积通过 `azure.post-process` 的 `channelMask` 第 18 位覆盖 `vibrance`，位编号从 0 开始。

主视口把白平衡和自适应饱和度压入 16 位。白平衡为零时，`vibrance` 步长为 0.01。
两者同时使用时，`vibrance` 步长为 0.1，白平衡每轴 15 档，零点附近采样较密。
单独使用白平衡时，每轴步长为 1。独立视图使用浮点参数。

导入器按优先级与权重合成已启用的 Volume。Beautify 的 `saturate` 写入 `vibrance`，URP 的 `ColorAdjustments.saturation` 写入 `saturation`。
项目色彩空间取自 `ProjectSettings.asset` 的 `m_ActiveColorSpace`。在线性空间中，Bloom 阈值取源值平方，对比度按 `1 + (contrast - 1) / 2.2` 换算。
`turboMode` 将 Bloom 强度乘 2，`bloomSpread` 映射到 0.05 至 0.95。超过原生上限的换算值会记录警告。

导入器按时段选择唯一启用且输出到屏幕的 `MainCamera`，读取附加相机数据和选定的 URP Renderer。
当活动 Beautify 的 `renderPassEvent` 小于 550 时，对比度先于 URP 色阶生效。
全局线性调色将对比度合入 `gradeLift` 和 `tint`，保留 `gradeGamma`，并将末级 `contrast` 置为 1。
相机来源不唯一、开启色调映射或换算结果超出字段范围时保留原有通道顺序。
时段报告的 `camera` 记录所选组件、抗锯齿模式、渲染事件和可用的顺序换算结果。
各时段主相机都使用 FXAA 时，未指定抗锯齿的工程采用原生尺寸的边缘过滤。显式工程设置优先。

源管线声明 `m_AdditionalLightsRenderingMode` 时，点光和聚光按 URP 的距离平方倒数和范围窗衰减。
模式 0 禁用附加灯，模式 1 和 2 都使用原生逐像素求值。缺少该字段时沿用 `smooth-inverse-square`。
自适应色度和散射使用引擎自身的计算模型。源算子选择 `Linear` 时关闭色调映射。

## 独立发布光照配置

[`lighting_profile.py`](../../tools/native_render/lighting_profile.py) 将参数应用到一份新的运行配置、窗景表和材质表。
源配置中的两份引用表应与它位于同一目录。输出目录使用尚未创建的路径。
以下命令从引擎目录运行，`$run` 指向已登记的受管目录。

```powershell
python -B tools/native_render/lighting_profile.py tools/importers/unity/profiles/roomscene_chiyin_runtime.json tools/native_render/roomscene-lighting.json "$run/lighting"
```

本例使用的 RoomScene 配置启用了 `sourceLighting` 与 `sourceMaterials`。发布结果供离线检查灯位、预览参数与材质标识。
实际导入时从 Unity 渲染器、灯组、烘焙数据和 Volume 重新生成材质与时段参数。源输入与编译结果的对应关系见
[`unity-import.json` 来源记录](../../tools/importers/unity/README.md)。
采用静态表的项目可将 `--runtime-config` 指向发布结果，导入器从配置所在目录读取配套表。

参数文件采用 `schemaVersion` 1。用 `lightingScenarios` 按名称选择时段，用 `interiorLights[].id` 定位已有灯具。
`skyViews` 按窗景名称覆盖天空字段。省略的时段、窗景和灯具保持原值。
引用重绑、重复键、未知目标和有损转换会阻止发布。

[`roomscene-lighting.json`](../../tools/native_render/roomscene-lighting.json) 提供四时段示例。
四个场景共用灯位集合。主光方向来自光源的世界变换，颜色按项目线性光强设置转换。
每个时段只启用活动层级中参与实时照明的灯。其余灯位显式关闭。烘焙探针使用各时段的原始强度。

非规则探针按源四面体插值。导入器沿有限四面体的边统计每个探针到最近相邻探针的距离，
以其中位数的一半为目标步长，保留按探针数计算的最低分辨率，最长轴最多划分 64 段。
采样报告的 `medianProbeSpacing` 和 `spacing` 分别记录源间距中位数和实际网格步长。
`Volume` 的活动覆盖项提供调色、亮度和泛光参数。亮度倍率以二为底取对数，得到曝光补偿值。

| 时段 | 主光强度 | 实时室内灯数 | 亮度倍率 | 原生泛光强度 | 线性泛光阈值 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 日间 | 0.70 | 3 | 1.295 | 0.60 | 1.21 |
| 日落 | 0.40 | 3 | 0.81 | 0.30 | 1.21 |
| 夜间 | 0.15 | 4 | 1.05 | 0.56 | 1.21 |
| 阴天 | 0.30 | 4 | 0.63 | 1.76 | 1.21 |

静态预览表保存源场景的四组基础天空、灯光与后期参数。导入时按当前大气、天气和光源重新生成。
特殊窗景保留独立天气、动画和前景。

角色材质按[风格化赛璐璐契约](stylized-toon-material.md)直接读取材质参数和纹理。示例只保留材质标识和分类作为后备。
独立使用[角色材质参数](character-material-profile.md)的项目可在 `materials` 中按类别设置 `angelRing`、`hair` 或 `softShadow`。

本例从源渲染管线的主光阴影和活动泛光层级得到以下渲染设置。命令行同名选项可用于独立复查。
源相机使用原生尺寸的边缘过滤。切换到超采样时可另行开启 `render.ssaaLineFilter`。

```text
--set render.mainLightShadowQuality=2 --set render.mainLightShadowFilter=5
--set render.bloomPyramidLevels=6 --set render.bloomWide=true
--set render.antiAliasing=1
```

使用[逐级重建](render-quality.md#逐级重建)时，可把泛光配置换为下列启动项。
强度、阈值、扩散量和过渡宽度继续跟随各光照方案。

```text
--set render.bloomPyramidLevels=4 --set render.bloomReconstruction=2 --set render.bloomResolution=1
```

## 常驻切换

需要连续播放角色动画时，在同一关卡内预载多组光照。
项目提供一份共同的相机、角色、脚本、反射环境和材质绑定。
烘焙网格按资源差异常驻显存。使用前核对目标机的显存预算。

常驻关卡缺少有效 HDR 环境图时，角色渲染器用关卡 `renderSettings.skyColor` 生成单位强度的环境贴图。
省略底色或底色接近黑色时使用线性 RGB `[0.12, 0.20, 0.34]`。
当前时段的天空强度逐帧作用于环境采样。窗外背景另由该时段的天空颜色和窗景参数控制。

修改关卡底色会使环境资源缓存失效。切换时段或窗景复用同一份预过滤结果。
单时段关卡仍按自身天空生成缺省环境图。有效 HDR 资源沿用原有采样与预过滤流程。

同一轮材质解析按模型路径检查槽位，按 UUID 复用材质绑定。
所有槽位校验通过后，关卡才会整体更新绑定。
热重载使用新的资产快照，重新解析贴图与材质指纹。
设置 `AZURERENDER_DECODE_WINDOW=1` 后，超过 16 个 glTF 模型的大批量检查最多使用四个线程。

在引擎目录按切换顺序列出已导出的烘焙名称。
下例读取 `export` 下的工程，额外发布一份可切换工程。

```powershell
python -B tools/importers/unity/bundle_lighting.py export profile.json East West --key 84
```

`profile.json` 的 `lightingScenarios` 需包含 `East` 和 `West`。
启动 `export/lighting-resident.azureproject`，按 T 循环切换。
键码可用 65 至 90。已绑定的键位会阻止发布。
脚本可直接设置 `azure.lighting-selector.index`，索引从 0 开始。
原始单时段工程保留各自的启动入口。

| 版本 1 的 `lightingVariants` 字段 | 约束 |
| --- | --- |
| `selector` | 包含 `azure.lighting-selector` 的节点标识 |
| `entries` | 2 至 32 项，首帧使用组件的初始索引 |
| `entries[].lightingScenario` | 每项都有唯一的 `preset`、主光和天空，角色补光统一启用或省略 |
| `entries[].activeNodes` | 该项可见的受控渲染节点，允许跨项共用 |
| `skyViews` | 可选，独立窗景选择器和 2 至 32 个窗景 |

受控集合是各项 `activeNodes` 的并集。集合外的节点保留原可见性。
打包器将 `sky.replaceNodes` 转成各时段的节点可见性。
切换辐照度网格时，版本 4 的 `irradianceVolume` 引用各项独占的可见节点。
共享网格沿用原绑定。采样参数必须一致。
关卡根节点可选择 `lightingScenario` 或 `lightingVariants` 其中一项。

Runtime 在加载时校验并解码各项，随关卡释放。
Player 在模拟完成后读取索引，将亮度、灯光、天空和可见性写入本帧快照。
索引越界或控制节点被移除时，使用初始项。
切换保留实体、动画播放时间和脚本状态。
开启 `--runtime-report` 可在 `routeFrames` 逐帧检查 `lightingVariant`。
基础动画样本位于 `animations[].samples`。
叠加层的状态、权重、混合方式和样本位于 `animations[].layers`。

## 独立窗景

在 `lightingVariants.skyViews.selector` 指定第二个带 `azure.lighting-selector` 的节点。
每个 `entries` 元素含唯一的 `name`、局部 `sky` 对象和可选的 `activeNodes` 数组。
`sky` 使用上表的字段，省略的字段沿用所选时段的值。空对象完整沿用该时段。
启用状态、光照强度、烘焙资源和天空替换列表由时段管理。
同一渲染节点只能由窗景或时段其中一张表控制。

```json
{
  "selector": "weather",
  "entries": [
    {"name": "Clear", "sky": {}},
    {"name": "Rain", "sky": {"particleKind": 1, "particleDensity": 0.45, "wind": -0.35}},
    {"name": "Show", "sky": {"aurora": 0.85, "starIntensity": 1.2}, "activeNodes": ["tower"]}
  ]
}
```

加载时解码各时段与窗景组合的天空参数。切换只选择对应快照、灯光和可见性。
脚本使用 `self:find("weather"):set("azure.lighting-selector", "index", 1)` 选雨景。
缺少控制节点或运行时索引超出选项范围时，各自回到关卡初值。
运行报告中的 `routeFrames[].skyView` 和 `lightingVariant` 分别记录两项选择。

导入配置在上述对象中加上 `schemaVersion` 1 与初始窗景名称 `initial`。
独立打包器读取顶层 `skyViews` 或命令行 `--sky-views` 指向的 JSON。
挂载 Canvas 的打包器读取 `uiPresentation.skyViews`，并在 Canvas 表中写入
`skyViews.selector`、`skyViews.targets` 和 `skyViews.initial`。
`targets` 将窗景名称映射到从零开始的序号。

导入时可在单项中用 `activeSubtrees` 指定若干段连续的层级名称。
例如 `[["World","Exterior"]]` 选取唯一匹配的子树及其中所有可渲染节点。
打包器在剔除隐藏节点前把路径转换为标识，拒绝歧义、空子树和重复控制。
[窗景配置示例](../../tools/importers/unity/profiles/roomscene_window_views.json)按项目窗景枚举排列。
安装后可独立选择室内时段。项目的访问条件、天气音效和剧情触发仍由项目脚本管理。

为已经精简的常驻关卡补充窗景时，使用
`unity_window_views.restore_sky_views(level, spec, source)`。
`source` 为同一工程在精简前合并的烘焙关卡，`level` 为现用关卡的内存副本。
只恢复被窗景引用且原先隐藏的静态绘制叶节点及对应资源。
层级、渲染节点、资源标识或子树解析结果冲突时整次操作失败，现用副本保持原状。
成功后将返回值存入画布数据的 `skyViews`。项目自行保存副本和发布清单。

## 固定视角回放核验

使用同次运行的 Player 报告、PNG 目录和回放规格。
工具核对帧序、场景修订号、动画采样和指定区域的颜色。

```powershell
python tools/native_render/lighting_replay.py runtime.json capture spec.json
```

双时段画廊示例使用固定相机和 30 帧每秒的采样率。
帧号取自 `routeFrames[].frame`，第 1 帧对应 `frame_000000.png`。
区域坐标按原始像素给出，右边界和下边界为开区间。

```json
{
  "schemaVersion": 1, "frames": 9, "fps": 30,
  "transitions": [[1, "warm"], [4, "cool"], [7, "warm"]],
  "node": "statue", "layers": ["gaze"], "inactiveClips": [8],
  "firstActiveFrame": 2, "maxRepeatedSamples": 0,
  "regions": {"glass": [0, 0, 3, 4]},
  "maxChannelDelta": 1, "minSwitchDelta": 8, "maxMeanStep": 3
}
```

基础层默认参与检查。`layers` 只列出需要持续采样的附加层。
在 `firstActiveFrame` 之前，尚未开始说话等情况允许附加层权重为零，仍须提供采样，权重须为有限非负数。
从 `firstActiveFrame` 开始，各层须有正权重且采样时间有变化。
`inactiveClips` 列出空动作编号，过渡结束后不得继续参与混合。
核验期间须保持关卡、相机位置、观察目标和视场角不变。

`maxRepeatedSamples` 可限制每层连续沿用上一帧动作编号和采样时间的次数。
设为 0 时，切换光照的当帧也必须继续采样。
定格动画可省略该字段，报告仍列出各层最长连续重复次数。

选择静止且不受角色遮挡的测区。RGB 通道均按 0 至 255 计算。
同一时段核对相邻帧与该时段首帧，允许的通道差为 `maxChannelDelta`。
回到先前时段时保留其首帧基准。`maxMeanStep` 限制相邻帧全图平均亮度差。
切换边界独立核对，至少一个区域的平均绝对差须达到 `minSwitchDelta`。
结果仅覆盖指定回放、采样频率、区域和阈值。

### 光照切换与动画连续性

在同一关卡以相同固定步长回放两次，保持相机、角色和动作输入一致。
改变第二次的切换时间，或让第二次始终停留在同一时段。
第二次可关闭截图回读，只需保留运行报告。

```powershell
python tools/native_render/lighting_replay.py runtime.json capture spec.json --reference-runtime control.json
```

对照报告至少要覆盖主报告的全部帧。超出部分不参与逐帧比较。
动作稳定后至少有一帧的光照状态须有差异，避免同一份报告自我比对。
核对两份报告的帧号、关卡、修订号、视角和全部动画节点。
按节点标识配对，逐项比较动作状态、层次顺序、混合权重与采样时间。
任何差异均会指出出错帧。动作差异还会列出节点标识。

报告的 `animationComparison` 记录帧数、时段不同的帧数、
动作稳定后时段不同的帧数，以及逐帧核对的动画器总数。
该检查覆盖 Player 上报的动画状态。角色顶点和像素表现需结合实拍核验。

### 运动细边的局部亮度检查

固定机位回放可在规格中增加 `edgeSurvey` 对象，检查整幅画面的短时亮度变化。
脚本继续读取同一份 Player 报告和 PNG 序列。
省略该对象时，只执行原有的静止区域、时段切换与动画检查。

```json
{
  "edgeSurvey": {
    "radius": 3,
    "threshold": 32
  }
}
```

| 字段 | 范围 | 含义 |
| --- | --- | --- |
| `radius` | 非负整数，小于图像长边 | 在前后帧各向四周取多少个像素 |
| `threshold` | 0 至 254 的整数 | 灰度越过局部范围的容许量 |
| `maxPixelsPerFrame` | 可选，从 0 到画面总像素数的整数 | 单个中间帧的候选像素上限 |

检查仅使用时段相同的连续三帧。时段变化时清空历史，至少需要一组三连帧。
以 BT.601 权重将显示 RGB 换算为 0 至 255 的灰度。
前后帧各取一个正方形邻域。超出画面的部分忽略。
半径为 3 时取 7×7 邻域，为 0 时只比较同一坐标。

合并两侧邻域的灰度范围。中间帧比上界亮或比下界暗的幅度超过阈值时，记为一个候选像素。
报告按中间帧编号，`firstPeak` 给出行优先顺序的首个峰值坐标。
原点在左上角，坐标从 0 开始。不存在越界时坐标为 `null`。

`candidatePixels` 逐帧累加，每个候选像素在该帧只计一次。
`activeCandidatePixels` 只统计三帧均已达到 `firstActiveFrame` 的组。
指定 `maxPixelsPerFrame` 后，任意一组超出上限都会使回放检查失败。
省略上限时，此项只提供观察数据。

镜片反射、细发束、书本遮挡与眼睑动作均可能产生候选。
检查时结合峰值前后的原帧和动作权重判断。
相关实拍见 [RoomScene 活动轮廓](../acceptance/a2-roomscene-lighting-2026-12-28.md#活动轮廓的局部变化)。
