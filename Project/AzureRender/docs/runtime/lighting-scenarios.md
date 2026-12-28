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

相机平移和帧号不参与噪声采样。云带和星点的经度采样均首尾相接。
星空由亮星和细星组成。细星按世界方向形成疏密不同的星群。
两层星点按像素覆盖范围滤波，叠加后先压低重合处的峰值，再应用 `starIntensity`。

天空沿地平线生成云带，两排尺度不同的弧面组成云沿。
云量较高时，云带逐渐过渡为漫射云幕。云层在星光之后合成。
背景与网格共用曝光、辉光和调色。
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
  `replaceNodes` 显式停用旧背景网格。重复标识和无效引用会阻止加载。
  窗框和透明玻璃保留自身几何与材质。
- `interiorLights` 按灯光标识调整启用状态、颜色和强度。
  颜色与色温沿用主光的优先级。`radius` 是局部灯的作用半径，单位为米。
  `falloff` 沿用灯具的距离衰减模型。
  可选 `legacy`、`range-power`、`smooth-inverse-square` 和 `inverse-square`。
  点光源和聚光灯可用 `inverse-square` 表现近处光斑。
  `range-power` 使用 `falloffExponent` 调整衰减曲线。
  `specularScale` 独立调节镜面反射。省略的字段取自关卡灯具。
  缺少目标时记录诊断。重复标识会阻止加载。
- `renderSettings` 复用关卡的曝光、阴影距离、滤波半径和后期控制。
  支持 `faceSoftness` 和版本 1 的 `nprLighting`。
  相机、管线和资产引用由关卡负责。

Unity 导入配置将各组参数存放在 `lightingScenarios` 中。
键名与对应烘焙名称一致。编译器写入版本号和 `preset`。
独立关卡保留各自的光照贴图与辐照度绑定。

## 常驻切换

需要连续播放角色动画时，在同一关卡内预载多组光照。
项目提供一份共同的相机、角色、脚本、反射环境和材质绑定。
烘焙网格按资源差异常驻显存。使用前核对目标机的显存预算。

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
