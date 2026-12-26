# Unity 烘焙反射探针导入

[Unity 场景编译器](unity-import.md)将反射探针写入关卡与导入清单。
[环境导入入口](../../tools/importers/unity/unity_environment.py)先收集所有探针和照明资产。
[反射转换模块](../../tools/importers/unity/unity_reflections.py)核对关联、颜色和布局。
编译过程仅读取源工程，生成资源随项目一起发布。

## 探针与烘焙表

组件直连按 `m_CustomBakedTexture`、`m_BakedTexture` 的顺序取首个非空引用。
外部图像通过 `guid` 定位文件，再按 `mainObjectFileID` 核对主对象。
没有声明时接受贴图主对象编号 `2800000` 和 `8900000`。

烘焙表适用于[烘焙模式](https://docs.unity3d.com/ScriptReference/Rendering.ReflectionProbeMode.html)的探针。
`m_Mode` 缺省按 0 处理。
显式的 `m_Scene` 和 `m_SceneGUID` 须指向当前场景。

[LightingDataAsset 字段](https://github.com/K0lb3/UnityPy/blob/master/UnityPy/classes/generated.py)中，
`m_BakedReflectionProbeCubemaps` 保存贴图引用。
`m_BakedReflectionProbes` 保存与其逐项对应的探针标识。
两列同时存在时，长度须一致。

| 关联依据 | 适用条件 | 清单中的 `association` |
| --- | --- | --- |
| 组件标识 | `targetObject` 指向反射探针组件。`targetPrefab` 为零时使用场景编号，否则使用实例编号与组件编号。也可提供场景组件的 `fileID` 引用。 | `identity` |
| 贴图引用 | 标识列缺省，且贴图的 `guid` 和 `fileID` 只匹配一个烘焙探针的直连引用。 | `texture-reference` |
| 单项对应 | 标识列缺省，场景仅有一张非空烘焙表、一行贴图和一个烘焙探针。停用的探针也参与计数。 | `single-baked-probe` |

同一目标的重复行全部跳过，跨表重复也适用。
直连与表项冲突时保留直连，并标出冲突行。
文件顺序、文件名和场景遍历顺序均不参与配对。
关联失败的表项不会触发贴图转换。

每条有效记录保留[第二版探针](../../src/render/ReflectionProbeJson.hpp)的空间与贴图绑定。
捕捉点取世界变换原点，盒中心计入局部偏移。
位置和偏移沿用场景的 Z 轴反射。
影响盒取世界轴对齐包围盒，斜向旋转产生诊断。

只有组件及其所有祖先均启用时，绑定才可进入关卡。
单个有效探针写入第二版 `reflectionProbe`。
多个有效探针生成[第四版反射探针集合](../runtime/reflection-probe-fields.md)。
集合按 `m_Importance` 从高到低排列。同优先级下，小体积优先，再按展开标识字典序排列。
相同贴图共用一个八面体数组层，最后一层在探针外提供零局部反射。
清单的 `fieldIndex` 和 `arrayLayer` 分别指向空间体积和图像层。
盒体投影保留原始捕捉点相对中心的偏移。零混合距离按一微米过渡处理。
最多启用 32 个局部体积，超限时保留其余记录并生成诊断。
源图像无法转换为数组时，宽松模式保留排序首位的单探针，严格模式拒绝发布。

## 六面布局与方向

PNG 与 JPEG 的六面输入须有立方贴图依据。
可用 `TextureImporter.textureShape: 2`、`generateCubemap: 5` 或立方图主对象编号 `8900000`。
显式的二维形状或球面投影与六面布局冲突。
[Unity 立方贴图布局](https://docs.unity3d.com/2022.3/Documentation/Manual/class-Cubemap.html)按左上角起算，每格均为等大的正方形。

| 布局 | 网格 | 面序 |
| --- | --- | --- |
| 横排 | 6 × 1 | 从左到右为 +X、−X、+Y、−Y、+Z、−Z。 |
| 竖排 | 1 × 6 | 从上到下为 +X、−X、+Y、−Y、+Z、−Z。 |
| 横十字 | 4 × 3 | 中行为 −X、+Z、+X、−Z。+Z 上下分别为 +Y 和 −Y。 |
| 竖十字 | 3 × 4 | 中行为 −X、+Z、+X。+Z 上下分别为 +Y 和 −Y。最下方的 −Z 面先旋转 180°。 |

设引擎射线为 `(x, y, z)`，对应源射线为 `(x, y, -z)`。
按[引擎立方图基向量](../../src/render/EnvironmentAsset.cpp)转换各面。
下表中的翻转作用于展开后的单面。

| 引擎面 | +X | −X | +Y | −Y | +Z | −Z |
| --- | --- | --- | --- | --- | --- | --- |
| Unity 面 | +X | −X | +Y | −Y | −Z | +Z |
| 翻转方向 | 水平 | 水平 | 垂直 | 垂直 | 水平 | 水平 |

输出为 `assets:/environment-<摘要>.azenv`。
文件以 `AZENV002` 开头，随后是小端无符号 32 位宽、高和层数。
六面按上表顺序存储线性小端 RGBA16F。
输出只含一个基础层，未生成粗糙度预过滤层。

## 颜色与边界

[图像加载器](../../src/assets/image/ImageCodec.cpp)按 sRGB 解码普通字节图。
导入器读取 `TextureImporter` 或其 `mipmaps` 中的 `sRGBTexture`。
缺省时参考 `linearTexture`，两者均缺省时沿用字节图约定。
六面转换只对 sRGB 的 RGB 通道做分段线性化，透明度保持线性。
ICC 配置、PNG 的 `cICP` 标记及互相矛盾的颜色声明均产生诊断。

2∶1 的 sRGB 全景图保留原文件，线性字节全景图写入 `AZENV001`。
Radiance HDR 与 OpenEXR 全景图保留原字节及扩展名。
导入器读取 RGBE 分辨率行或 [OpenEXR 数据窗口](https://openexr.com/en/latest/OpenEXRFileLayout.html)核对尺寸。
浮点像素解码与数值范围校验由引擎负责。

单张输入受工程读取上限和 64 MiB 图像上限约束。
单轴至多 8192 像素，总像素数至多 16,777,216。
盒半尺寸须为正，强度与混合距离须非负。
写入探针的参数须可表示为有限单精度数。

## 清单与诊断

`unity-import.json` 的 `reflectionProbeTable` 记录总行数和成功绑定数。
每个探针的 `probeID` 区分预制体实例。
`bakedSource` 指明表项和关联依据，`textureSource` 记录图像及转换信息。
普通模式保留未映射项的来源和诊断，严格模式遇到诊断时取消发布。

| 诊断 | 处理方式 |
| --- | --- |
| `ambiguous-baked-probe-requires-explicit-identities` | 补齐组件与实例标识列，或在组件上直连贴图。 |
| `duplicate-baked-probe-identity` | 核对同一场景各照明资产，每个探针保留一行。 |
| `baked-probe-table-scene-mismatch` | 选择当前场景的照明资产，核对两处场景标识。 |
| `probe-texture-requires-matching-image-fileID` | 让引用指向图像主对象，核对同一文件下的精灵与贴图编号。 |
| `probe-image-requires-cubemap-layout-conversion` | 核实贴图导入形状和投影，按上表导出明确的六面布局。 |
| `probe-color-space-requires-unambiguous-srgb-or-linear-rgb` | 将源图转换为 sRGB 或同原色的线性 RGB，统一颜色标记并移除嵌入配置。 |
| `probe-conversion-requires-eight-bit-rgb-or-hdr-panorama` | 使用八位 RGB 或 RGBA，保留浮点亮度时导出 2∶1 HDR 全景图。 |
| `probe-hdr-requires-2-to-1-panorama` | 核对文件头与数据窗口，导出标准 2∶1 全景图。 |

[合成测试](../../tests/importers/unity/test_unity_reflections.py)通过公开编译入口核对关卡、清单和二进制像素。
从引擎目录运行以下命令。`$run` 指向本次任务的工作目录。

```powershell
python -B tests/importers/unity/test_unity_reflections.py --work-dir $run
```

### 双探针校验

[校准场景生成器](../../tests/importers/unity/studio/generate.py)生成 `Assets/Probes.unity`。
左盒的捕捉点低于中心 2.25 米，向右观察时应采到绿色顶面。
去除偏移后，同一条射线落到红色侧面。右盒六面均为蓝色。
两个盒体的交叠区采用半米过渡宽度。

将该场景严格编译到独立目录，再经共享调度运行[原生采样检查](../../tests/importers/unity/studio/check_field.py)。
三个位置参数依次为输出项目目录、构建目录和本次任务工作目录。
检查覆盖两个捕捉位置下的盒内、重叠区、边缘与盒外颜色及剩余权重。
