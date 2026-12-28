# Unity 材质导入

`material_slot(compiler, model, reference, slot)` 读取 Unity 文本材质，返回模型内的 glTF 材质索引及原生材质槽绑定。
空引用返回 `(None, None)`。非空引用须能解析到对应的材质对象，启用的纹理须能解码。
导入器按序列化属性解释材质，未命中画像的自定义着色器产生来源诊断。

| Unity 输入 | 导入结果 |
| --- | --- |
| `_BaseColor`、`_Color`；`_BaseMap`、`_MainTex` | 基础色因子及纹理。每组优先采用前面的属性，纹理跳过空引用。 |
| `_BumpMap`、`_NormalMap`，以及 `_BumpScale` | 切线空间法线纹理及强度。输入采用已解码的 RGB 法线。 |
| `_Metallic`、`_Smoothness`、`_Glossiness` | 无遮罩时写入金属度及粗糙度，粗糙度等于 1 减光滑度。 |
| `_UseReflection` | 值为 0 时用粗糙度 1、金属度 0 近似漫反射面。保留介质反射和遮蔽通道。值为 1 或省略时读取金属度与光滑度。 |
| `_MaskMap` | 将源 G、反相 A、R 依次写入 glTF 的遮蔽、粗糙度、金属度通道。源 B 通道不参与这三个量的计算。 |
| `_MetallicGlossMap` | 源 R 提供金属度，源 A 提供光滑度。光滑度乘数依次取 `_GlossMapScale`、`_Smoothness` 或默认值 1，再换算粗糙度。 |
| `_OcclusionMap`、`_OcclusionStrength` | 单独遮蔽贴图的 G 通道写入 glTF 遮蔽采样使用的 R 通道。单独贴图优先于打包遮罩。 |
| `_UseEmission` | 值为 0 时跳过自发光颜色和贴图。值为 1 或省略时读取已保存的属性。 |
| `_EmissionColor`、`_EmissionMap` | 自发光因子及纹理。高于 1 的强度使用 `KHR_materials_emissive_strength`。 |
| `_Surface`、`_Mode`、`_AlphaClip` 及透明关键字 | 生成 `OPAQUE`、`MASK` 或 `BLEND`。裁剪阈值依次取 `_Cutoff`、`_AlphaCutoff` 或 0.5。混合与裁剪同时启用时采用裁剪并记录诊断。 |
| 自定义透明通道 | 声明 `_TransparentMode` 且基础色透明度小于 1 时检查混合因子。`_SrcBlend` 为 1 或 5 且 `_DstBlend` 为 10 时采用 `BLEND`。显式裁剪优先，预乘混合记录近似诊断。 |
| `_Ramp`、`_RampTex`、`_RampMap` | 接受至少两个采样点的单行纹理，写入 `azureRenderMaterial.diffuseRamp`。 |
| `_ShadowColorLut` | 接受高度为 2 至 64、宽度为高度平方的横排立方查找表。 |

## 透明模板与局部反射

默认映射识别两种[原生材质模板](../runtime/material-stencil.md)用法。
透明写入面按 `always` 比较，在深度通过时用 `replace` 写入参考值。
无光照叠加面按 `equal` 比较，只在匹配像素上叠加颜色。
导入结果包含这类材质时，项目描述会启用 `materialStencil`。

| 用途 | 源属性 |
| --- | --- |
| 写入面 | `BLEND`，比较值 8、通过动作 2，源因子 1 或 5，目标因子 10 |
| 叠加面 | 比较值 3、通过动作 0、`_AsUnlit=1`、`_ZWrite=0`，源与目标因子均为 1，采用加法 |
| 共同约束 | `_StencilRef`、读写掩码均为 0 至 255 的整数。模板或深度失败时保持原值 |

两类通道都要求完整颜色掩码和加法混合操作。
叠加面使用基础贴图和颜色，纯色输入使用白色纹理。
包含独立法线、自发光或阴影查找表的材质保留原有通道。
显式裁剪沿用裁剪规则。
深度比较支持小于、小于等于和始终通过。

队列优先采用材质的 `m_CustomRenderQueue`。
沿用着色器设置时读取文本 `.shader` 的命名队列和整数偏移。
解析的文件记入来源清单。缺少队列时采用 3000。
[公开夹具](../../tests/importers/unity/studio/stencil_gpu.py)用独立开关和投影边界检查覆盖。

## 显式材质画像

`compile.py` 通过 `--material-profiles PATH` 读取 UTF-8 JSON 清单。
工具调用方将 [`unity_material_profiles.load_profiles(path)`](../../tools/importers/unity/unity_material_profiles.py) 的返回值赋给 `project.material_profiles`。
同一份清单可以用于多个项目，单次导入期间保持不变。
属性缺省、值为 `None` 或未命中时，材质沿用 `generic` 和标准属性映射。

每条规则只指定 `material` 或 `shader` 之一。
前者匹配材质引用，后者匹配 `m_Shader`。
两者都要求非零的 32 位十六进制 GUID 和非零的有符号 64 位 fileID。
GUID 忽略大小写，fileID 接受整数或规范十进制字符串。

材质规则优先，整条替换着色器规则，包括别名。
匹配只使用这两项资产标识，与规则顺序、名称、语言及路径无关。
清单只声明属性对应关系和数值，纹理引用来自材质本身。
重复键、同类重复标识、未知字段、资源索引、路径、表达式和越界参数均拒绝加载。

### 几何 Studio 色卡示例

将下例保存为 `profiles.json`，按色卡的实际引用替换标识和属性名。
第一条为共享着色器指定双瓣高光，后两条单独指定材质画像。
两条材质规则使用标准属性。

```json
{
  "schemaVersion": 1,
  "rules": [
    {
      "shader": {"guid": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "fileID": 4800000},
      "class": "hair",
      "aliases": {
        "_Tint": "_BaseColor", "_Albedo": "_BaseMap",
        "_Detail": "_BumpMap", "_Depth": "_BumpScale",
        "_Transparent": "_Surface", "_Clip": "_AlphaClip",
        "_Edge": "_Cutoff", "_Steps": "_Ramp"
      },
      "styleParameters": [1, 1, 0.4, 0.8],
      "hair": {
        "power": 320, "strength": 1.2, "rampRow": 4, "strandShift": -0.15,
        "cameraOffset": [0, 0.1, 0], "upperLimit": 1.5
      }
    },
    {
      "material": {"guid": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "fileID": "2100000"},
      "class": "skin",
      "rim": {"color": [1, 0.8, 0.6], "intensity": 0.4, "width": 0.25}
    },
    {
      "material": {"guid": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "fileID": "2100001"},
      "class": "fabric"
    }
  ]
}
```

### 属性和参数

`aliases` 从自定义 Unity 属性名映射到下表的标准属性。
源名称采用 ASCII 标识符，保留已有标准属性及其同义名。
目标唯一，序列化类型须与目标一致。
源属性缺失时记录诊断，重复赋值和别名冲突会中止导入。

| 属性组 | 可用目标与范围 |
| --- | --- |
| `m_TexEnvs` | `_BaseMap`、`_BumpMap`、`_Ramp`、`_ShadowColorLut`、`_MaskMap`、`_MetallicGlossMap`、`_OcclusionMap`、`_EmissionMap` |
| `m_Colors` | `_BaseColor`、`_EmissionColor` 各分量取 0 至 1，自发光 RGB 上限为 65504。 |
| `m_Floats` 或 `m_Ints` | `_Metallic`、`_Smoothness`、`_GlossMapScale`、`_OcclusionStrength`、`_Cutoff` 取 0 至 1。`_BumpScale` 取 −8 至 8。 |
| 枚举和开关 | `_Surface`、`_AlphaClip`、`_UseEmission`、`_UseReflection` 取 0 或 1。`_Mode`、`_Blend` 取整数 0 至 3。`_Cull` 取整数 0 至 2。近似处理仍会产生诊断。 |

清单支持 `generic`、`skin`、`hair`、`fabric` 和 `metal`。
输出共用 `azureRenderMaterial` 版本 2 和 `.azurematerial` 版本 3 的 `surface`。
命中规则时按类别保留原生默认特性，单行色带追加 `diffuse-ramp`。
色带占用原生遮蔽槽，同时指定遮蔽纹理时记录诊断。

| 可选字段 | 约束和用途 |
| --- | --- |
| `baseColorTint` | 三个 0 至 1 的线性 RGB 乘数。导入时写入底色因子，保留原始 Alpha。 |
| `emissionScale` | 取 0 至 16，作用于已启用的自发光颜色。纹理仍控制发光区域。超出单位范围的亮度写入 `KHR_materials_emissive_strength`。 |
| `radianceScale` | 取 0 至 16，控制材质着色后的辐亮度。缺省值为 1。 |
| `styleParameters` | 四个数依次控制卡通着色、阴影、高光和边缘光。前两项取 0 至 1，后两项取 0 至 4。缺省时采用原生类别默认值。 |
| `hair` | 仅限 `hair` 类。提供时须包含 `power`（1 至 2048）、`strength`（0 至 4）、`rampRow`（整数 0 至 9）和 `strandShift`（−1 至 1）。可选 `cameraOffset` 为三个绝对值至多 16 的数，`upperLimit` 大于 0 且至多 16。 |
| `rim` | 适用于其余四类，写入 `colorAdjustment.rim`。线性 RGB `color` 及 `intensity` 取 0 至 16，`width` 取左闭右开区间 [0, 1)。 |

普通发丝沿用 `hair-anisotropy`，两瓣共用幂次和强度。
`strandShift` 调整次瓣偏移，`upperLimit` 限制主瓣总量。
`rampRow` 选择内置高光色带行，`_Ramp` 提供单行漫反射色带。
发丝边缘光采用 `styleParameters` 第四项，详见[头发高光与边缘光](npr-light-response.md)。

灯罩与灯泡共用图集时，可用 `emissionScale` 调整灯泡亮度。
照到邻近表面的光线由[关卡灯具](../runtime/lighting-scenarios.md)提供。
导入报告的 `profile` 记录底色与自发光乘数。

## 坐标与光照贴图

网格输出时已翻转 V。
表面纹理的 Unity 缩放和偏移 `(sx, sy, ox, oy)` 对应 glTF 变换 `(sx, sy, ox, 1 - sy - oy)`。
各纹理共用一组变换时，导入器将变换写入图元的 UV0。
源坐标与变换相同的图元共用一个访问器。

光照贴图使用 UV1。
`lightmap(compiler, model, renderer)` 绑定成功后返回图集记录。

同一材质内各表面纹理要求不同变换时，导入器记录各槽变换和冲突原因，宽松模式沿用原 UV0。查找表使用自身的采样坐标，其非默认缩放或偏移单独报告。原生材质随对应的已变换网格使用。

### 已导出场景的光照贴图

`unity_lightmap_uv.repair_clamped_lightmap(document, buffer, uv_source)` 用于检查已有的 Unity glTF 导出。
传入模型文档、原始二进制缓冲区和渲染器的 `uvSource`。
仅处理声明为 `uv0-clamp` 的紧密排列三角形网格。
原生 UV1 和批处理重映射保持原样。

函数按实际绘制的索引比较两个 UV 流。
若有效表面三角形在贴图边界退化，返回去掉对应 `azureLightmap` 的文档副本。
该材质继续使用场景间接光。其余材质、纹理和顶点保持不变。
无需修复时返回 `None`。

## 输出与审计

同一导入任务按 Unity GUID 和 fileID 编译一次材质。原生 `.azurematerial` 通过 UUID 绑定，各模型按自身图像和纹理索引重建引用，各槽保留独立槽名。审计记录列出来源路径、fileID、输出资产、属性映射、未支持原因、表面变换、有效关键字和失效关键字。空纹理引用和被高优先级别名取代的纹理分别标记为 `unassigned` 和 `shadowed-alias`。

未知属性、无法解释的有效关键字、查找表尺寸错误及需要近似的混合模式进入诊断。失效关键字作为来源信息保留。严格导入遇到诊断即拒绝发布结果。

使用清单时，`unity-import.json` 的 `materialProfiles.sha256` 记录清单摘要。
命中的材质增加 `profile`，记录 `matchedBy`、`guid`、`fileID`、`class` 和 `aliases`。
`mapped`、`unsupported` 和属性诊断使用 Unity 原名。
