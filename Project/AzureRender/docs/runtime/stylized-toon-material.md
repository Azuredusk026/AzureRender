# 风格化赛璐璐材质

在 glTF 的 `materials[i].extras.azureRenderMaterial` 写入版本 2 材质。
`stylizedToon` 对象使用版本 1，独占光照计算。完整约束见[材质 Schema](../../schemas/azure_render_material.schema.json)。

```json
{
  "schemaVersion": 2,
  "class": "fabric",
  "stylizedToon": {
    "schemaVersion": 1,
    "shadowColor": [0.586, 0.609, 0.738, 1],
    "shadowBorder": 0.6,
    "shadowBlur": 0,
    "shadow2ndColor": [0.616, 0.641, 0.777, 1],
    "shadow2ndBorder": 0.473,
    "shadow2ndBlur": 0.035,
    "lightMaxLimit": 1,
    "asUnlit": 0.15,
    "shadowBorderMask": 2
  }
}
```

适用类别为 `generic`、`skin`、`face`、`hair`、`fabric`、`metal`，覆盖模式为 `OPAQUE` 或 `MASK`。
保留 glTF 底色、法线、裁切和双面设置。`features` 可省略，也可指定一种投影覆盖策略 `geometry-shadow` 或 `sqrt-alpha-shadow`。
独立的 `angelRing`、`softShadow`、`nprDiffuse`、金属粗糙度贴图和遮蔽贴图使用其他表面模型，加载器拒绝混用。

静态、不透明的 `generic` 材质可同时使用自发光和 `extras.azureLightmap`。
UV1 光照贴图替代探针漫反射，保留实时直射、阴影和局部灯。黑色与强度 0 均表示没有烘焙贡献。
自发光使用 glTF 的 `emissiveFactor`、`emissiveTexture` 与 `KHR_materials_emissive_strength`，在受光限幅之后累加。
启用自发光时可用纯色描边。光照贴图允许使用纯色边缘阴影。每个槽位只能绑定一个来源。

## 自发光颜色动画

`stylizedToon.emissionColorTrack` 可让饰品、灯带或标牌按场景时间变色。示例使用线性插值，在两秒内完成一次循环。

```json
{
  "emissionColorTrack": {
    "colorSpace": "srgb",
    "interpolation": "linear",
    "loop": true,
    "keys": [
      {"time": 0, "value": [1, 0.25, 0.5]},
      {"time": 1, "value": [0.25, 0.5, 1]},
      {"time": 2, "value": [1, 0.25, 0.5]}
    ]
  }
}
```

每条曲线有 2 至 256 帧。`time` 以秒为单位，首帧为 0，转换为单精度后严格递增，末帧至多为 86400。
`value` 是范围为 0 至 1 的 RGB。`step` 保持前键值，`linear` 在两键之间插值。
`cubicSpline` 要求每帧同时提供 `inSlope` 和 `outSlope`，分别为入点和出点的 RGB 每秒变化量，范围为 −4096 至 4096。
另两种插值方式省略切线。先在 `colorSpace` 声明的 `srgb` 或 `linear` 空间插值，再限幅并转为线性颜色。

游戏使用与姿态相同的呈现时间，未提供姿态时钟的视图使用场景时间。
时间加上可选的 `offsetSeconds` 后按末帧时间循环，关闭 `loop` 时停在最近端点。
偏移量默认为 0，范围为 −86400 至 86400 秒。

`binding` 默认为 `material`，按最终材质槽采样，同槽共享相位。
设置为 `renderer` 时，多个实例可复用同一材质和曲线，在各自的起点播放。
这类曲线可提供 `restColor`，取值范围和颜色空间与关键帧相同，默认为白色。
未绑定、停播和未到起点的实例均使用静止颜色。

节点上的 `azure.material-emission` 组件选择槽位和播放时钟。以下配置在呈现时间 1.125 秒时启动本节点的 `lamp` 槽。

```json
{
  "type": "azure.material-emission",
  "version": 1,
  "data": {
    "slot": "lamp",
    "gain": 1,
    "playColorTrack": true,
    "trackStartSeconds": 1.125
  }
}
```

`playColorTrack` 默认为 false。`trackStartSeconds` 是非负秒数，默认为 0。
播放时先减去起点，再应用曲线偏移。重新播放时同时更新起点与播放开关。
`targetNode` 可指定其他节点，省略时指向自身。每个目标实例的每个槽位只能绑定一个控制器。
隐藏的渲染节点暂停提供已启用播放的控制项。独立控制节点可以省略渲染资源。
`gain` 在 0 至 32 范围内独立控制亮度，默认值为 1。

曲线逐通道乘入已有的线性自发光值。直接用曲线指定颜色时，将 `emissiveFactor` 设为 `[1, 1, 1]`，保留遮罩与发光强度。
材质须启用正强度自发光。透明度与实例发光增益保持独立，省略曲线时颜色乘数恒为白色。

使用 [颜色动画检查](../../tests/python/test_toon_emission_track_gpu.py) 采集六帧，分别验证三种插值、负偏移循环和静态光照贴图。
默认使用设备选择的绑定路径，附加 `--fixed` 可检查固定绑定与串行录制。
附加 `--instances` 时同时检查共享材质的独立起点、远程控制、静态增益和隐藏控制节点。

## 光照输入

网格的 glTF 材质可在 `extras.azureProbeAnchor` 写入同一模型内的节点索引，索引从 0 开始。
每个实例按当前动画姿态和模型变换计算锚点世界位置。共享材质替换保留源槽位的锚点。
Unity 导入器对使用混合光照探针且显式指定同一骨架内 `m_ProbeAnchor` 的渲染器写入该值。
缺省时按片元位置采样。UV1 烘焙贴图与锚点互斥。

探针方向由主光方向乘线性亮度与一阶系数的通道均值相加得到。亮度权重为 `(0.0396819152, 0.458021790, 0.00609653955)`。
明暗两侧在正反方向的三分之二处求值，共用球谐样本和二阶项。边界处按探针覆盖率补入环境光。
分阶方向对一阶系数均值的竖直分量取绝对值，再加入主光和附加灯方向。每盏附加灯按衰减后 RGB 均值加权。
灯光颜色先叠加，法线夹角仅参与最终分阶。光照先钳制再按 `asUnlit` 混入单位光照，漫反射和最终输出均受上限保护。

颜色采用 sRGB 的 RGB 或 RGBA 数组。阴影、边缘阴影和描边各通道范围为 0 至 1。
`rimColor`、`rimIndirColor`、`backlightColor`、`matcapColor`、`reflectionColor` 的 RGB 允许 0 至 16。
上传时仅将 RGB 转为线性，超过 1 的分量按 2.2 次幂解码。所有 Alpha 均为 0 至 1，省略时取 1。
Unity 导入器将底色和自发光的 RGB 转换为 glTF 线性系数。自发光强度乘以源颜色的 Alpha 和 `_EmissionBlend`。
原始 `unityLilToon` 记录保留序列化颜色。`stylizedToon` 按原值写入，上传时解码一次。
将 Unity 材质中已启用的属性去掉前导下划线，首字母改为小写。导入器按着色器变体与功能开关选择有效输入。

| 功能 | 字段与约定 |
| --- | --- |
| 三阶阴影 | `shadowColor`、`shadowBorder`、`shadowBlur`、`shadowReceive` 分别控制乘色、半兰伯特阈值、过渡宽度、实时阴影接收率。二、三阶将前缀换为 `shadow2nd`、`shadow3rd`，缺省颜色透明，接收率继承首阶。零宽度按一个片元的导数覆盖抗锯齿。三阶受影和逆光按主光与探针修正方向的单位向量距离减弱遮挡。`shadow-visibility` 输出修正前的可见性。 |
| 色阶抗锯齿 | `aaStrength` 为可选数值，范围为 0 至 1，对应 `_AAStrength`。影响三阶阴影、阴影过渡带、边缘阴影、逆光、阶梯高光和两种边缘光。 |
| 局部光接收 | `receiveLocalShadows` 为布尔值，默认 `true`。设为 `false` 时，点光和聚光灯保留衰减、光锥、接收范围和方向贡献，跳过当前材质的局部遮挡采样。主光、投影体和相邻材质独立。 |
| 双面边缘光 | `rimBackfaceMask` 为布尔值，默认 `false`。设为 `true` 时，背面同时屏蔽直接和间接边缘光，保留边缘阴影。对应 `_RimBackfaceMask`。 |
| 双面逆光 | `backlightBackfaceMask` 为布尔值，默认 `false`。设为 `true` 时，仅屏蔽背面的逆光透射。对应 `_BacklightBackfaceMask`。 |
| 阴影混合 | `shadowStrength` 默认 1，`shadowEnvStrength` 默认 0。`shadowBorderColor` 与 `shadowBorderRange` 控制交界色。`shadowMaskScale` 和 `shadowMaskBias` 为三个通道的缩放和偏移，分别取自 `_ShadowAOShift` 的 xz、yw 和 `_ShadowAOShift2` 的 x、y。 |
| 阴影底色 | `shadowMainStrength` 对应 `_ShadowMainStrength`，取 0 到 1，默认 0。取 1 时在环境光混合前，阴影颜色额外乘一次线性底色。 |
| 光照范围 | `asUnlit` 向单位光照混合。`lightMinLimit` 和 `lightMaxLimit` 在线性空间限制光照，默认 0 和 1，上限也约束叠加高光后的结果。`radianceScale` 在材质输出后生效。 |
| 边缘光 | `rimColor`、`rimBorder`、`rimBlur`、`rimFresnelPower`、`rimDirRange`、`rimDirStrength`、`rimIndirColor`、`rimIndirRange`、`rimIndirBorder`、`rimIndirBlur`。方向强度默认 0，设为 1 可独立控制明暗两侧。`rimEnableLighting`、`rimShadowMask`、`rimMainStrength` 控制光照、遮蔽与底色混合。 |
| 边缘阴影 | `rimShadeColor`、`rimShadeBorder`、`rimShadeBlur`、`rimShadeFresnelPower`。只有启用边缘阴影时才导出颜色。 |
| 逆光 | `backlightColor`、`backlightBorder`、`backlightBlur`、`backlightDirectivity`、`backlightReceiveShadow`、`backlightMainStrength`、`backlightViewStrength`、`backlightNormalStrength`。 |
| 遮罩与背面 | 默认在分阶前乘阴影遮罩。启用 `shadowPostAO` 时先分阶，在覆盖率钳制前乘遮罩。`backfaceForceShadow` 默认 0，取 1 时将背面的三阶受光覆盖率置零。 |
| 材质捕获 | `matcapEnabled` 省略时按贴图绑定判断。显式开启且没有绑定贴图时使用白色。`matcapColor` 与贴图相乘，`matcapBlendMode` 可取 `normal`、`add`、`screen`、`multiply`。`matcapEnableLighting` 与 `matcapMainStrength` 分别控制乘入光照和底色的比例，默认均为 0。 |
| 镜面与环境 | `applySpecular`、`applyReflection` 分别开启主光高光和环境反射，默认均为真。两项共用 `reflectionColor` 与反射贴图。`smoothness`、`specularToon`、`specularBorder`、`specularBlur` 控制高光形状。赛璐璐高光对半角余弦使用平方粗糙度的倒数作指数。独立检查用 `direct-specular` 和 `reflection`。 |
| 轮廓 | 启用外轮廓的变体写入 `outlineWidth` 和 `outlineColor`，沿用[视距缩放描边](outline-projection.md)的宽度单位，范围 0 至 8。零表示关闭。 |

## 色阶覆盖

省略 `aaStrength` 时，常规阈值以边界为中心，宽度取材质过渡宽度和片元导数宽度的较大值。
启用 `shadowPostAO` 的阴影从下界开始计算，缺省导数倍率为 1。

显式指定 `aaStrength` 时，先按阈值左右各半个过渡宽度确定上下界，边界色带的下界另减 `shadowBorderRange`。
两个端点分别限制在 0 至 1。有效宽度为区间长度加 `aaStrength × fwidth(x)`，最大为 1。
从下界起线性计算覆盖率，后置遮罩在覆盖率限制到 0 至 1 之前相乘。
有效宽度为零时采用硬切，等于阈值的片元属于亮侧。显式的 0 关闭导数扩展并保留材质过渡宽度。

## 纹理槽位

每项纹理引用都是 glTF `textures` 表内的非负整数下标。例中的 2 指 `textures[2]`。
背面强度和两项材质捕获比例的范围为 0 到 1。上传时各自就近量化到 127 个等分间隔，端点精确，最大绝对误差为 1/254。
布尔开关使用 JSON 布尔值。导入器将源材质的数值开关转换后写入。

同一源图可以分别作为颜色和数据引用，按用途建立采样视图。UV 采用主纹理坐标，MatCap 使用视空间法线。
下表给出各槽位的默认编码。`stylizedToon.textureColorSpaces` 可按槽位声明 `"srgb"` 或 `"linear"`。
例如 `"textureColorSpaces": {"shadowBorderMask": "srgb", "rimColorTex": "linear"}` 对这两张贴图分别指定解码方式。
声明必须包含至少一个已绑定的槽位。Unity 导入器读取纹理的 `TextureImporter.sRGBTexture` 或 `mipmaps.sRGBTexture`。
同一文件的多处声明须一致。缺省时读取旧版 `linearTexture`，再按下表取默认值。Alpha 始终保持线性。

| 槽位 | 字段 | 采样 |
| --- | --- | --- |
| 0、1 | glTF 底色和法线 | sRGB 底色、线性法线 |
| 2 | `shadowBorderMask` | 线性 RGB 依次调制三阶阈值输入 |
| 3 | `outlineTex` 或自发光 | sRGB 描边乘色需要正宽度。自发光使用主 UV |
| 4 | `rimShadeMask` 或光照贴图 | 线性 R 调制边缘阴影。烘焙光使用线性 RGB 与 UV1 |
| 5 | `matcapTex` | sRGB 材质捕获颜色，缺省关闭 |
| 6 | `backlightColorTex` | sRGB 逆光颜色 |
| 7 | `rimColorTex` | sRGB 直射和间接边缘光颜色 |
| 8 | `reflectionColorTex` | sRGB 反射颜色，Alpha 控制权重 |

遮罩缺省取白，缺失引用和越界下标会使导入失败。
贴图和参数绑定见 `src/assets/StylizedToon.hpp`、`src/assets/StylizedToonMaterial.hpp`。
着色模型依据本地 lilToon 1.8.5 的材质属性和 `Shader/Includes/lil_common_frag.hlsl` 独立实现。参考项目采用 MIT 许可，版权归 lilxyzw 所有。

## 采集清单

使用 `--capture-dir` 采集场景时，在帧目录的 `capture_manifest.json` 查看 `materialInventory`。
每个材质槽给出材质名、序号、来源和引用它的图元数，未使用的槽位保留零计数。
关卡含有 `stylizedToon` 时，`materialProfileSchemaVersion` 为 2，`qaStateFingerprintVersion` 为 5。
其余关卡的这两项分别为 1 和 4。按材质读取版本时使用该项的 `profileVersion`。

`materialInventory[i].stylizedToon` 记录加载后的颜色、首阶阴影边界与模糊、亮度范围、无光混合和轮廓宽度。
`textures` 按本页槽位表的字段名列出已绑定的贴图。`index` 是 glTF 纹理索引，`slot` 是材质槽号，
`settings` 标明导入时采用的色彩空间和采样设置。指定探针和抗锯齿强度时，清单另存 `probeAnchor` 和 `aaStrength`。

`surfaceLayout` 标明材质行布局，`surfaceFingerprint` 取自提交给表面着色器的打包行。
`lightingWord` 记录光照模式和标记。配置自发光轨道时，`emissionColorTrack` 记录绑定方式、
线性静止颜色与源曲线指纹 `sourceFingerprint`。两类指纹采用 FNV-1a-64，参与场景状态标识 `qaStateHash`。
对照时先核对版本，再核对状态标识和可读字段。逐帧曲线采样结果与贴图文件内容需分别检查。

## 单帧契约验证

[材质响应](../../tests/python/test_toon_response.py)在一张图中检查 16 个解析色块。
附加 `--edges` 检查双面光照。上下两组的三角形绕序相反，四列覆盖两种遮罩的全部组合。
红通道显示透射，绿通道和蓝通道分别显示直接边缘光和间接边缘光。
覆盖材质捕获的开关、白色默认值、底色与明度乘积、主光高光、遮罩顺序和背面投影。
`--local-shadows` 在一帧内检查红色主光、绿色点光、八个遮挡片和十六块材质。点光的六个视图同时提交。
`--lights` 用红色主光、来自背面的蓝绿色附加光和四组探针检查能量、钳制与分阶边界。
每块检查中心 6 × 6 像素，各通道容差为 3 级。下列用例使用独立目录。

```powershell
python -B tests/python/test_toon_response.py --player "$build/AzurePlayer.exe" --output "$run/response"
python -B tests/python/test_toon_response.py --player "$build/AzurePlayer.exe" --fixed --output "$run/response-fixed"
python -B tests/python/test_toon_response.py --player "$build/AzurePlayer.exe" --lights --output "$run/response-lights"
python -B tests/python/test_toon_response.py --player "$build/AzurePlayer.exe" --edges --output "$run/response-edges"
python -B tests/python/test_toon_response.py --player "$build/AzurePlayer.exe" --coverage --output "$run/response-coverage"
```

使用同一份 Release Player，按验证范围在调度器中执行单帧采样。`$run` 指向当前任务的产物目录，每个用例使用独立的空输出路径。

```powershell
python -B tests/python/test_stylized_toon_gpu.py --player "$build/AzurePlayer.exe" --case front --output "$run/front"
python -B tests/python/test_stylized_toon_gpu.py --player "$build/AzurePlayer.exe" --case back-fixed --output "$run/back"
python -B tests/python/test_stylized_toon_gpu.py --player "$build/AzurePlayer.exe" --case baked --output "$run/baked"
python -B tests/python/test_stylized_toon_gpu.py --player "$build/AzurePlayer.exe" --case chroma --output "$run/chroma"
python -B tests/python/test_stylized_toon_gpu.py --player "$build/AzurePlayer.exe" --case probes --output "$run/probes"
```

正光用例检查三阶颜色、硬切与软边宽度、光照限幅、MatCap、反射及边缘光。
逆光用例使用固定纹理槽，检查透射、共享遮罩的两种编码和中性曲线灰阶。
烘焙用例在明亮天空下关闭直射光，分别检查零强度、UV1 间接光、蓝色自发光与两者叠加。零强度色样应保持黑色。
色度用例设置 `vibrance=1.42`，检查中性灰、冷暖低饱和色和高饱和色的 sRGB 输出，每通道允许 2 个色阶误差。
探针用例在同一网格的四个材质槽位交叉绑定节点，核对红蓝色样、一阶方向贡献和阴影底色相乘。
各自的 `pixels.json` 记录色样中心值和边界过渡像素数。固定色样只用于检验着色方程，场景外观另用实际资源复核。
