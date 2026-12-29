# 角色材质画像

角色材质通过 glTF 的 `extras.azureRenderMaterial` 配置。
画像版本 2 使用显式类别和特征选择公共着色能力。
需要三阶阴影、方向边缘光和逆光透射时，使用[风格化赛璐璐材质](stylized-toon-material.md)。
场景光照下，皮肤、脸、发、衣料、金属和眼分别计算。
光源颜色、能量与阴影来自场景灯光。

## 管线朝向

加载时按普通材质及各材质类别分别收集单双面需求。
每种需求包含正常与镜像两个正面定义。
主颜色、表面快照及提前深度共用该需求范围。
交换链重建使用已加载材质重新计算所需组合。

材质绑定属于资源布局身份。
改变绑定或材质配置后，按资源加载流程建立管线。
管线由角色渲染器持有，并在重建与卸载时释放。
检查范围见[朝向需求验证](../acceptance/nr/material-facing-demand.md)。

## 投影覆盖

版本二可声明一种显式投影覆盖特征。
`geometry-shadow` 使用完整表面几何投影。
`sqrt-alpha-shadow` 使用基色纹理 Alpha 的平方根。
覆盖率与阴影像素的确定性梯度噪声比较。

两项特征互斥，`showcase` 类别禁止声明。
节点透明度继续参与覆盖计算。
混合表面将节点透明度乘入平方根覆盖率。
其他表面先执行节点的几何空间覆盖。

显式投影覆盖也适用于乘色及覆盖表面。
省略两项特征时，投影采用现行 Alpha 规则。
完整材质文档与稀疏参数覆盖保留该特征。
图像检查见[投影覆盖验收](../acceptance/nr/material-shadow-coverage.md)。

## 高光像素积分

`hair-pixel-integral` 显式启用投影头发响应的像素积分。
该特征要求版本二的头发材质画像。
画像同时声明 `hair-anisotropy` 与 `hair-projected-ramp`。
角色渲染器通过现有材质特征字消费该选择。

专用着色器由同一源文件生成。
管线按已加载材质及混合类别创建。
主颜色与深度快照共用采样策略。

积分使用 4×4 个子像素位置。
UV 梯度在覆盖退出及非一致灯光分支前计算。
参数、双法线及条纹纹理使用对应子像素梯度。
二维高光表继续按零级采样。

每个位置分别计算主叶、次叶及条纹响应。
主次叶分别平均，条纹保留亮度与饱和度的关联矩。
UV、几何基底及位置采用片元内梯度展开。
局部灯的法线响应与高光共同积分。

主灯同时核对参数图 B 通道、色带 Alpha 和照明缩放。
基础颜色和透明覆盖继续使用其所属通道。

模式三按几何基底的局部变化选择采样方式。
法线及切线的梯度和至多为百万分之一时，基底视为恒定。
恒定基底使用扣除光栅抖动的空间积分。
变化基底使用真实时序位置的子样本足迹。

颜色与运动通道共用基底判断函数。
恒定基底的已积分表面使用部分历史响应。
混合表面使用空间积分，并保持完整透明响应。
首帧、历史重置及空间模式使用 4×4 空间积分。

视图运行期标记与作者材质特征分别持有。

公共画像采用二十三行、368 字节及九个材质纹理槽。
当前布局版本为二十一。
环境选择及主光阴影来源见[材质照明接收](material-lighting-reception.md)。
`rows[19].w` 保存公共出射辐亮度倍率。

该倍率的输入及消费见[材质辐亮度](material-radiance.md)。

该特征复用现有资源、描述符及材质文档入口。
缺省画像使用所声明的来源采样规则。
正式内容晋升依赖原生及高采样联合验收。

分项结果见[像素积分验证](../acceptance/nr/projected-hair-pixel-integral.md)。

## 漫反射色带

`diffuse-ramp` 特征需要 `diffuseRamp` 对象。
对象字段为 `schemaVersion: 1` 与整数 `texture`。
`texture` 引用 glTF 纹理表，纹理必须指向有效图像。
图像宽度至少为 2，高度必须为 1。

色带按线性数据采样，边界采用钳制。
加载器关闭 mip，并将各向异性设置为 1。
色带占用风格遮罩槽。
`face` 类别及带 `faceSdf` 的画像使用独立脸部规则。

```json
{
  "schemaVersion": 2,
  "class": "fabric",
  "features": ["diffuse-ramp", "silhouette-outline"],
  "diffuseRamp": {"schemaVersion": 1, "texture": 3}
}
```

版本、未知色带字段、非法纹理及槽位冲突均被拒绝。
带特征的材质必须提供完整色带对象。
纹理采样与场景逐灯照明共用运行解释。

## 头发数据

`hair` 类别配合 `hair-anisotropy` 特征消费头发数据。
`hair.dataTexture` 为可选的 glTF 整数纹理索引。
四通道数据保存两组切线空间法线。
RG 用于表面，BA 用于独立高光法线。

`hair.dataNormalY` 可取 `positive` 或 `negative`。
默认值为 `negative`，表示加载器使用现有解码方向。
`positive` 输入由加载器反相 G、A 后进入统一解码。
声明方向时必须同时提供 `dataTexture`。

```json
{
  "schemaVersion": 2,
  "class": "hair",
  "features": ["hair-anisotropy", "silhouette-outline"],
  "hair": {
    "power": 200,
    "strength": 1.3,
    "rampRow": 3,
    "strandShift": 0.1,
    "dataTexture": 4,
    "dataNormalY": "positive"
  }
}
```

| 字段 | 约束 |
| --- | --- |
| `power` | 有限数，1 至 2048 |
| `strength` | 有限数，0 至 4 |
| `rampRow` | 整数，0 至 9 |
| `strandShift` | 有限数，绝对值至多 1 |
| `cameraOffset` | 可选，三个有限数，绝对值至多 16 |
| `upperLimit` | 可选，有限数，大于 0 且至多 16 |

上述双叶高光使用引擎的幂次与偏移模型。
二维投影高光通过独立特征选择。
具体原生候选的绑定状态见[场景角色验收](../acceptance/nr/character-scene-lighting.md)。

## 发丝光环与柔和明暗交界

版本 2 的受光角色材质可按类别添加一组可选参数。
未配置时保持材质原有明暗和高光。无光照、乘法合成、叠加、折射和多层无光照纹理不能使用这两组参数。
以下为材质片段，数值和颜色均需有限。Unity 导入规则使用相同字段，由导入器补入子对象的 `schemaVersion`。

```json
{
  "angelRing": {
    "schemaVersion": 1,
    "strength": 0.11,
    "width": 0.17,
    "elevation": 0.43,
    "anisotropy": 0.62,
    "color": [0.97, 0.97, 1.38]
  }
}
```

`hair` 材质启用 `hair-anisotropy` 后可设置 `angelRing`。
法线在相机上轴的投影决定光带位置。几何法线保持整体弧度，贴图法线分离局部发束。
发丝方向与光照半程向量控制各向异性。光带随视角、主光和遮挡变化，受主高光上限约束。
法线投影和发丝项均按像素导数展宽并补偿峰值。

| 字段 | 范围和含义 |
| --- | --- |
| `strength` | 0 至 4，线性增益 |
| `width` | 0.01 至 1，法线投影空间的光带宽度 |
| `elevation` | −1 至 1，光带中心 |
| `anisotropy` | 0 至 1，0 仅保留弧形光带，1 完全按发束聚光 |
| `color` | 线性 RGB，每通道 0 至 4 |

```json
{
  "softShadow": {
    "schemaVersion": 1,
    "strength": 0.6,
    "width": 0.28,
    "threshold": 0.18,
    "occlusion": 0.7,
    "color": [0.54, 0.42, 0.38]
  }
}
```

`skin`、`face` 和 `fabric` 材质启用 `stylized-shadow` 后可设置 `softShadow`。
主光方向与表面法线的点积确定交界。平滑过渡和阴影图可见度共同调节直接与环境漫反射。
镜面、自发光与轮廓光保持各自的强度。投影边缘的滤波仍由主光阴影设置控制。

| 字段 | 范围和含义 |
| --- | --- |
| `strength` | 0 至 1，阴影着色强度 |
| `width` | 0.01 至 1，明暗交界半宽 |
| `threshold` | −1 至 1，交界中心 |
| `occlusion` | 0 至 1，主光遮挡对交界颜色的影响 |
| `color` | 线性 RGB 乘数，每通道 0 至 1 |

## 二维投影高光

`hair-projected-ramp` 选择版本 1 的投影模型。
材质须使用版本 2、`hair` 类别及 `hair-anisotropy`。
`hair.projectedRamp` 提供参数与纹理。
`hair.dataTexture` 提供两组独立法线。

`parameterTexture` 保留原始 RGBA 参数图。
R 控制各向异性轴，G 控制主叶，A 控制次叶。
`rampTexture` 保留至少 2×2 的二维线性色带。
色带按双坐标、LOD 0、线性钳制采样。

```json
{
  "schemaVersion": 1,
  "parameterTexture": 5,
  "rampTexture": 6,
  "primaryShift": -0.02,
  "secondaryShift": 0.02,
  "intensity": 1.3,
  "secondaryRange": 0.5,
  "edgeFade": 5,
  "specularNormalScale": 1,
  "surfaceNormalScale": 1,
  "directionX": 0,
  "secondaryColor": [0.4091445, 0, 0.000337746],
  "objectBasis": [1, 0, 0, 0, 1, 0, 0, 0, 1],
  "surfaceResponse": "strand-diffuse",
  "diffuseScale": 0.96
}
```

`surfaceResponse`、`diffuseScale` 与 `tangentSign` 为可选字段。
其余字段必须出现，未知字段和版本在加载时拒绝。
偏移使用有符号值，源值转换式为 `2 * value - 1`。
`objectBasis` 为列主序的正交单位基。

对象基随实例和图元变换进入世界空间。

`surfaceResponse` 默认为 `layered`。
该响应将专用发丝高光叠加到通用表面。
`strand-diffuse` 消费漫反射与专用发丝高光。
其通用直射镜面与环境镜面贡献为零。

`diffuseScale` 为 0 至 1 的有限数，默认为 1。
该值独立控制漫反射能量。
`strand-diffuse` 的场景灯漫反射倍率为 1。
该模式通过显式缩放表达材质的能量系数。

固定源着色器画像使用 `strand-diffuse` 与 0.96。
转换器保留原始参数图，移除通用 ORM 绑定。
该画像的参数 B 通道仍待原生阴影与色带支持。
兼容粗糙度占位值为 1，金属度为 0。

| 字段 | 范围 |
| --- | --- |
| `primaryShift`、`secondaryShift` | -1 至 1 |
| `intensity` | 0 至 16 |
| `secondaryRange` | 0 至 1 |
| `edgeFade` | 0 至 64 |
| 两项法线缩放 | 0 至 8 |
| `directionX` | -16 至 16 |
| `secondaryColor` 各线性颜色分量 | 0 至 64 |

两个法线均先重建 Z，再缩放 XY。
投影模型直接组合插值后的法线与切线。
最终方向在组合后归一化。

`tangentSign` 默认值为一，合法值为一或负一。
该值补偿来源与目标的切线手性约定。

材质帧的行列式符号参与发丝轴的两次叉积。
切线手性按同一帧转换后参与分数权重混合。
实例镜像、材质帧反射和纹理法线方向分别处理。

来源转换通过 `--projected-tangent-sign` 显式提供约定。
程序计算的色带坐标使用原生 V 域。
来源转换按该域归一化高光表的纵轴。
原始与归一化图像均记录内容指纹。

表面法线消费背面翻转，高光法线保留原方向。
投影视线与法线决定色带第二坐标。
次叶指数为 `trunc(max(1 - secondaryRange, 0) * 200)`。

方向灯消费主叶和次叶，局部灯消费主叶。
半向量与光能来自宿主的实际场景灯光。
源主灯虚拟方向和全局增益具有独立验收范围。
独立条纹分支及原生采样器仍须运行证据核验。

该模式独占材质纹理槽 5、6、7。
分别存放二维色带、双法线与原始参数图。
`hair-ramp`、脸部 SDF 与场景覆盖特征存在槽位冲突。
加载器拒绝相应特征及输入对象的组合。

材质表由渲染器加载并持有，卸载时统一释放。
固定与索引路径使用同一表和稳定材质索引。
片元阶段需要六个存储缓冲区。
每个描述符集合需要十一个存储缓冲区。

通用双叶高光、合成表面和原生候选分别验证。
零投影及退化切线使用宿主的确定性保护。
原生画面等价性须由真实场景对照建立。

## 径向眼表面

`eye-radial-surface` 选择公共径向眼表面。
画像使用版本 2、`eye` 类别和第 17 位特征。
`eyeSurface` 对象使用版本 1。
画像可组合 `silhouette-outline`。

槽 0 提供基色，槽 4 提供单行漫反射色带。
槽 5 提供 RGBA Matcap。
基色与 Matcap 的 RGB 执行一次颜色解码。
色带四通道和两项 Alpha 均保持线性。

几何绘制模式为 `OPAQUE`。
省略 `alphaMode` 使用 glTF 不透明默认值。
显式字段按原始 JSON 类型和内容校验。
眼表面遮罩使用基色 Alpha。

照明来源须为 `host-authored`。
照明模型须为 `host-lambert`。
绑定 27 使用公共二十三行画像。眼表面参数占用表首字段。
固定与索引路径共用稳定材质索引。

GI、反射和原生绑定各有独立适配契约。
原生配方的 `readyForImport` 保持 `false`。
完整配置和验收范围见[径向眼表面](eye-radial-surface.md)。

## 乘法合成

画像版本 2 支持 `multiply-composite` 特征。
`composite` 对象使用版本 1 及 `multiply` 模式。
材质类别允许 `generic` 与 `overlay`。
glTF 的 `alphaMode` 必须为 `BLEND`。

```json
{
  "schemaVersion": 2,
  "class": "overlay",
  "features": ["overlay", "multiply-composite"],
  "composite": {"schemaVersion": 1, "mode": "multiply"}
}
```

线性颜色按 `Cdst * mix(1, tint, alpha)` 合成。
`tint` 来自基础颜色纹理及其材质因子。
`alpha` 同时消费纹理、材质因子与节点透明度。
染色因子使用无光照颜色，场景光照作用于接收表面。
`coverageScale` 可将覆盖率乘以零至一的标量，默认值为一。
`composite.depthPrepass` 为可选布尔字段，默认关闭。
设为 `true` 时，须通过 `receiver` 选择 `eye` 或 `face` 接收类别。
启用前置深度时，`blendDepth` 与该配置互斥。
开启场景深度测试时，前置通道写入接收范围内的最近覆盖深度。
着色通道依据该深度对相应图元执行乘色。

单采样常规着色使用光栅化深度。最近深度乘色只处理通过覆盖判定的脸部接收片元。若水平方向或垂直方向上相对的两个邻点均为脸部接收面，深度向相机移动两个可表示单位。深度预处理与乘色使用同一判定。
预处理拥有该材质的深度策略，仅写深度。后续绘制继续按场景深度测试。
`receiver` 可声明 `eye` 或 `face`，分别匹配不透明快照中的眼部或脸部类别。
表面类别和当前深度测试共同决定覆盖。
四倍多重采样时，每个样本按其不透明表面类别独立匹配。空背景不参与类别匹配。
省略 `receiver` 时，覆盖由现有几何和深度测试决定。

该模式仅写主颜色附件，并保留目标透明度。
法线附件和深度保持接收表面的值。
覆盖层参与深度测试，阴影绘制跳过该模式。
深度比较为 `LESS_OR_EQUAL`，支持同面滤片。

透明实例及图元保持内容规定的提交顺序。

特征表允许 `overlay` 与 `neutral-fallback` 配合使用。
其他特征以及非法类别、版本和模式在加载时拒绝。
配置对象与显式特征必须同时出现。
原生模板、预深度和屏幕遮罩具有独立的验收范围。

模式校验与实际固定机位见[乘色前置深度验收](../acceptance/nr/composite-nearest-depth-mainline.md)。

## 无光照表面

画像版本 2 支持 `unlit-surface` 特征。
`surface` 对象使用版本 1 和 `lighting: unlit`。
材质类别允许 `generic` 与 `emissive`。

```json
{
  "schemaVersion": 2,
  "class": "emissive",
  "features": ["emissive-mask", "unlit-surface"],
  "surface": {"schemaVersion": 1, "lighting": "unlit"}
}
```

输出为线性基础颜色与显式自发光之和。
自发光消费 `emissive-mask` 及 glTF 自发光因子。
基础纹理与自发光纹理各自执行颜色解码。
直接照明、GI、反射与角色高光的贡献为零。

透明度消费纹理、材质因子与节点透明度。
普通透明混合使用直通 RGB，管线只预乘一次。
深度测试、透明排序和节点生命周期遵循公共规则。
不透明、裁切与透明表面均可使用该模型。

特征表仅允许 `unlit-surface` 与 `emissive-mask`。
加载器拒绝透射、厚度及不兼容的特征组合。
配置与显式特征必须同时出现。
非法版本、未知字段、空值及重复特征均被拒绝。

`AzureEngine.UnlitSurfaceGpu` 检查输出及普通 PBR。
原生转换按已核对的身份与照明开关选择该模型。
实际运行常量、滚动纹理与软交界独立验收。

## 漫反射颜色组合

`nprDiffuse` 显式选择影色色表与色带组合。
参数具有独立版本和宿主入射光照契约。
直接光、环境及辐照体积消费同一颜色响应。
字段及所有权见[角色漫反射组合](npr-diffuse.md)。

## 材质颜色调整

版本二的通用、皮肤、脸部、布料和金属光照材质可声明 `colorAdjustment`。
对象版本为一。亮度 `brightness`、对比度 `contrast` 和饱和度 `saturation` 取值范围为 0 至 16，默认值均为 1。
线性颜色 `tint` 采用 RGB 与混合权重，RGB 各通道取值范围为 0 至 16，权重取值范围为 0 至 1。默认值为 `[1,1,1,0]`。

材质对完成光照合成的线性颜色依次应用饱和度、以 0.5 为中心的对比度、亮度与颜色混合。
`rim` 可声明独立的材质轮廓着色。该对象需要线性 RGB `color`、强度 `intensity` 和起始阈值 `width`。
颜色与强度范围为 0 至 16，起始阈值范围为 `[0,1)`。
轮廓权重在 `1 − |N·V|` 达到阈值时开始增加，到 1 时达到完整强度。
颜色调整与轮廓贡献共同使用材质辐亮度倍率，Alpha 沿材质自身的覆盖规则处理。
未声明颜色调整的材质使用默认光照合成。

## 轮廓与验证

模式三的混合 Alpha 覆盖按输出像素积分。
运行期位三十由视图持有，作者输入经提交时清除。
完整响应及叠层规则见[时序抗锯齿](temporal-antialiasing.md)。
验收见[混合细线覆盖](../acceptance/nr/blend-temporal-coverage.md)。

`silhouette-outline` 按材质开启背面壳外轮廓。
显式外轮廓使用每实例独立的实面覆盖遮罩。
壳片元在自身覆盖内部被丢弃，外缘保留描边。
后景实例的覆盖保持前景实例的外缘。

遮罩包含同实例可见的非透明表面。
透明覆盖层与展示底座按各自绘制规则筛除。
单面剔除、镜像绕序与双面状态跟随正式表面。
节点渐隐继续使用完整覆盖及独立透明度。

每次外壳绘制均设置有效瓦片或无瓦片哨兵。
传统全局描边的全不透明实例保持无瓦片合批。
遮罩图集受设备尺寸与每帧 128 MiB 预算约束。
布局按实际渲染分辨率计算容量。

内部边缘继续消费场景的 `innerOutline` 设置。
通用场景表面使用其原有轮廓规则。
场景角色特征可独立于全局 `stylized` 开关消费。

`AzureRender.CharacterRepair` 验证画像加载和拒绝条件。
`AzureTools.NativeCharacter` 验证原生材质转换。
`AzureRender.OutlineCoverageRecording` 验证瓦片归属与剔除。
`AzureEngine.SilhouetteCoverageGpu` 验证内部覆盖与实例重叠。

场景灯光图像验证使用 `test_scene_character_gpu.py`。
测试证据按程序与着色器指纹关联到验收批次。

## 材质类别管线

主颜色与颜色副本按资产中出现的类别准备特化管线。
非混合材质使用已准备的类别变体。
普通不透明材质继续采用所属的快速路径。
头发像素积分、混合和专用合成各用所属管线。

类别变体共用既有片元程序及材质布局。
特化常量一记录材质类别，动态特征位保持帧级语义。
每个类别有四种朝向配置，两类通道分别持有资源。
每类通道的类别管线上限为四十份。

该计数对应基础类别管线。
显式照明及[独立裁剪](material-coverage.md)选择附加管线。
附加资源按场景材质集合的策略建立并回收。

主颜色数量由 `materialClassPipelineCount` 记录。
未准备的类别采用动态材质管线。
初始化失败统一回收已创建的类别及普通材质管线。
卸载和热重载遵守所属渲染器的提交退役规则。

## 最终颜色精度

版本二的受光不透明及遮罩材质可声明 `r11g11b10-output`。
该特性对最终 RGB 执行向零量化，Alpha 按位保留。
数值范围及组合规则见[材质输出精度](material-output-precision.md)。
