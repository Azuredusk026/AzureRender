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

## 光照输入

网格的 glTF 材质可在 `extras.azureProbeAnchor` 写入同一模型内的节点索引，索引从 0 开始。
每个实例按当前动画姿态和模型变换计算锚点世界位置。共享材质替换保留源槽位的锚点。
Unity 导入器对使用混合光照探针且显式指定同一骨架内 `m_ProbeAnchor` 的渲染器写入该值。
缺省时按片元位置采样。UV1 烘焙贴图与锚点互斥。

受光方向由主光亮度和探针一阶系数共同决定。明暗两侧共用一份球谐样本和二阶项，
一阶项按相反方向求值。边界处按探针覆盖率补入环境光。

颜色采用 sRGB 的 RGB 或 RGBA 数组。阴影、边缘阴影和描边各通道范围为 0 至 1。
`rimColor`、`rimIndirColor`、`backlightColor`、`matcapColor`、`reflectionColor` 的 RGB 允许 0 至 16。
上传时仅将 RGB 转为线性，超过 1 的分量按 2.2 次幂解码。所有 Alpha 均为 0 至 1，省略时取 1。
Unity 导入器将底色和自发光的 RGB 转换为 glTF 线性系数。自发光强度乘以源颜色的 Alpha 和 `_EmissionBlend`。
原始 `unityLilToon` 记录保留序列化颜色。`stylizedToon` 按原值写入，上传时解码一次。
将 Unity 材质中已启用的属性去掉前导下划线，首字母改为小写。导入器按着色器变体与功能开关选择有效输入。

| 功能 | 字段与约定 |
| --- | --- |
| 三阶阴影 | `shadowColor`、`shadowBorder`、`shadowBlur`、`shadowReceive` 分别控制乘色、半兰伯特阈值、过渡宽度、实时阴影接收率。二、三阶将前缀换为 `shadow2nd`、`shadow3rd`，缺省颜色透明，接收率继承首阶。零宽度按一个片元的导数覆盖抗锯齿。 |
| 阴影混合 | `shadowStrength` 默认 1，`shadowEnvStrength` 默认 0。`shadowBorderColor` 与 `shadowBorderRange` 控制交界色。`shadowMaskScale` 和 `shadowMaskBias` 为三个通道的缩放和偏移，分别取自 `_ShadowAOShift` 的 xz、yw 和 `_ShadowAOShift2` 的 x、y。 |
| 阴影底色 | `shadowMainStrength` 对应 `_ShadowMainStrength`，取 0 到 1，默认 0。取 1 时在环境光混合前，阴影颜色额外乘一次线性底色。 |
| 光照范围 | `asUnlit` 向单位光照混合。`lightMinLimit` 和 `lightMaxLimit` 在线性空间限制光照，默认 0 和 1，上限也约束叠加高光后的结果。`radianceScale` 在材质输出后生效。 |
| 边缘光 | `rimColor`、`rimBorder`、`rimBlur`、`rimFresnelPower`、`rimDirRange`、`rimDirStrength`、`rimIndirColor`、`rimIndirRange`、`rimIndirBorder`、`rimIndirBlur`。方向强度默认 0，设为 1 可独立控制明暗两侧。`rimEnableLighting`、`rimShadowMask`、`rimMainStrength` 控制光照、遮蔽与底色混合。 |
| 边缘阴影 | `rimShadeColor`、`rimShadeBorder`、`rimShadeBlur`、`rimShadeFresnelPower`。只有启用边缘阴影时才导出颜色。 |
| 逆光 | `backlightColor`、`backlightBorder`、`backlightBlur`、`backlightDirectivity`、`backlightReceiveShadow`、`backlightMainStrength`、`backlightViewStrength`、`backlightNormalStrength`。 |
| 材质捕获和反射 | `matcapColor` 与贴图相乘，`matcapBlendMode` 可取 `normal`、`add`、`screen`、`multiply`。`reflectionColor`、`smoothness`、`specularToon`、`specularBorder`、`specularBlur` 控制环境反射和主光高光。 |
| 轮廓 | 启用外轮廓的变体写入 `outlineWidth` 和 `outlineColor`，沿用[视距缩放描边](outline-projection.md)的宽度单位，范围 0 至 8。零表示关闭。 |

## 纹理槽位

每项纹理引用都是 glTF `textures` 表内的非负整数下标。例中的 2 指 `textures[2]`。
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

## 单帧契约验证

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
