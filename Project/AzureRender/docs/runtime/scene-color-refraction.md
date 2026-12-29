# 场景颜色折射

阶段索引为 NR2，公共入口为 glTF 材质配置。
透明表面可读取同帧不透明场景的 HDR 颜色。
启用折射材质时，快照先写入当前视角的天空 RGB，再绘制不透明遮挡物。
天空保留快照的空深度和覆盖标记，折射因此可同时采样窗外背景和室内前景。
偏移由独立线性贴图的 RG 通道控制。
具体材质来源和参数由项目资产持有。

## 配置

在材质的 `extras.azureRenderMaterial` 中配置：

```json
{
  "schemaVersion": 2,
  "class": "generic",
  "features": ["scene-refraction"],
  "sceneRefraction": {
    "texture": 0,
    "uvTransform": [0.7, 0.7, 0, 0],
    "tint": [1, 1, 1, 1],
    "contribution": 0.8,
    "environmentRetention": 0,
    "brightness": 0.271,
    "distortionStrength": 0.008
  }
}
```

材质的 `alphaMode` 使用 `BLEND`。
`texture` 引用同一 glTF 的纹理索引。
默认使用 UV0，变换依次为缩放与偏移。
特征组合支持表面遮蔽和发光通道。

| 字段 | 默认值 | 合法范围 |
| --- | --- | --- |
| `texture` | 必填 | 有效整数纹理索引 |
| `uvTransform` | `[1,1,0,0]` | 四个有限值，绝对值至多 65536 |
| `tint` | `[1,1,1,1]` | 四个有限非负值，至多 65536 |
| `contribution` | `0.8` | 零至一 |
| `environmentRetention` | `0` | 零至一 |
| `brightness` | `1` | 零至 64 |
| `distortionStrength` | `0` | 零至一，单位为屏幕 UV |

色调的 RGB 用于场景颜色，Alpha 保留供格式扩展。
表面输出透明度采用源基色纹理与因子的 Alpha。
材质对象、队列、索引及数值错误进入导入诊断。

### 双层流动折射

`sceneRefraction.flow` 提供两张线性高度图的独立流动。主图沿用 `sceneRefraction.texture`，第二张图由 `flow.texture` 指定。两层共用 `uvTransform`。阿尔法混合、场景颜色快照和深度保护沿用折射表面的规则。

```json
{
  "texture": 1,
  "primaryVelocity": [0, 0.1],
  "secondaryVelocity": [0, 5],
  "secondaryStrength": 0.75,
  "oscillation": [-0.2, 0, 6]
}
```

速度使用每秒 UV 单位，每个分量的绝对值至多 64。第二层强度范围为零至一。渲染器从两张高度图的红色通道取前向梯度，以各自速度和场景时钟推进采样坐标，再按强度合成屏幕偏移。流动高度图使用重复寻址。

可选字段 `flow.oscillation` 依次给出 U 振幅、V 振幅和角速度。振幅的绝对值至多 1，角速度的绝对值至多每秒 1024 弧度。
两层共同增加 `amplitude * sin(seconds * angularSpeed)` 的偏移。渲染器使用当前帧已写入的场景时钟，只调整本次绘制的常量副本。省略该字段或角速度为零时只应用线性流动。

Unity 导入配置 `scenery.surfaces.flow.oscillationAxis` 可选 `u` 或 `v`，将源材质的 `_FlapOffset` 和 `_FlapSpeed` 分别映射到所选轴的振幅和角速度。导入器按轴配置读取这些参数。

### 内置四边形绑定

Unity 窗面可使用未绑定的内置四边形，或绑定到原父变换下的单一隐藏静态叶节点。导入器在写入前核对各套独立烘焙和合并关卡。叶节点必须含有效资源且仅含隐藏的 `azure.renderable`。可见、被选择器或画布引用、带子节点、改挂父节点和重复占用都会导致导入失败。

各套独立烘焙保留原始四边形。合并关卡在同一父节点下增加窗景选择器控制的折射叶节点，`compactStatic` 负责裁去已无引用的旧叶节点。

## 消费公式

```text
offset = (sampleLinear(distortionMap, uv0 * scale + shift).rg * 2 - 1) * strength
weight = saturate((1 - alpha) / max(1 - contribution, 0.01))
background = sampleSceneColor(depthSafeUV) * tint.rgb * brightness
transmitted = background + environmentRetention * ambientSpecular
specularLighting = directSpecular + ambientSpecular
surface = diffuseLighting + lerp(specularLighting, transmitted, weight) + emission
```

`environmentRetention` 控制透射分量中保留的间接镜面光。
该值为一时，间接镜面光完整保留。
该值为零时，直接与间接镜面光按相同比例参与混合。
背景色调和亮度只作用于透射的场景颜色。

深度保护先尝试完整偏移，再尝试四分之一偏移。
背景线性深度大于等于片元深度时采用该坐标。
两个偏移均被前景遮挡时使用原屏幕坐标。
场景颜色采用镜像寻址。每个双线性采样点单独读取深度。
颜色纹素中心按两张快照的分辨率映射到深度纹素。
前景纹素的混合权重为零，其余权重按总和归一化。
有效权重总和至多为 0.00001 时读取原屏幕坐标的颜色。

深度比较采用相机前向距离。零深度代表缺少遮挡信息。
深度容差为片元距离与一的较大值乘以 0.0001。
该容差用于过滤邻近纹素，避免同一表面的量化误差。

调色板保持既有 128 字节材质常量布局。
折射特征使用独立的常量解释规则。
导入侧将命名参数映射至该规则。
项目配置以命名对象表达参数。

| GPU 存储 | 折射语义 |
| --- | --- |
| `styleParameters` | UV 缩放与偏移 |
| `hairParameters.xyz` | 贡献、亮度与偏移强度 |
| `matcapColor` | 折射色调 |
| `lamShadowColor.a` | 透射分量保留的间接镜面光比例 |
| 纹理槽 4 | 线性偏移图 |

## 生命周期与边界

场景渲染器拥有不透明颜色和线性深度快照。
可见折射材质触发快照绘制。
渲染图记录写入到采样的依赖和布局切换。
透明绘制完成后随场景资源统一释放。

折射读取不透明表面，不包含透明表面递归。
透明混合与排序使用既有透明队列。
物理折射率、厚度和壳体模式属于后续扩展。
雾、曝光及原生表面光照由各自机制验收。

## 验证

`AzureRender.SurfaceResponseGpu` 包含 38 个数值探针。
折射部分覆盖权重、混色、深度退让和镜像坐标。
导入测试覆盖线性像素保留及非法参数拒绝。
透明队列限制也进入导入回归。

`AzureEngine.SceneRefractionGpu` 使用公开平面夹具。
六组捕获覆盖无遮挡、透射、亮度响应、固定描述符及两种遮挡顺序。
无偏移且亮度为一时，透射与无遮挡背景逐像素相等。
边缘测试将蓝色平面置于玻璃前方和后方。
折射偏移为水平方向 0.375 像素，最近深度仍在后方。
前景组的边缘蓝色与无遮挡组相差至多一个色阶。
背景组须保留蓝色平面参与过滤产生的颜色变化。

`tests/python/test_flowing_scene_refraction_gpu.py` 以固定时间步分别回放静止、仅主层、仅第二层和双层流动。夹具采样可见玻璃和不透明前景内部，核对两条流动通道的独立响应及前景遮挡。

本机证据根为 `build/runs/20261017-175206-nr-playable-integration-d4e789/`。
公开夹具收据为 `public-scene-refraction-v2/summary.json`。
原生公式依据见[玻璃来源调查](../research/2026-10-18-native-glass-consumer.md)。

### 亚像素边缘验证

调度 6434 在旧采样路径复现前景漏色。
调度 6436 与 6437 使用同一公开场景和发布版播放器。
两次均关闭 Vulkan 校验层，分别使用常规采样和四倍多重采样。

| 配置 | 无遮挡蓝通道 | 前景组边缘 | 背景组边缘 | 蓝色平面内部 |
| --- | ---: | ---: | ---: | ---: |
| 6434 单点深度 | 60 | 180 | 180 | 232 |
| 6436 逐点深度 | 60 | 60 | 180 | 232 |
| 6437 逐点深度与多重采样 | 60 | 60 | 180 | 232 |

调度 6439 的四组流动折射各回放 13 帧。
前景内部变化超过六个色阶的像素数均为零。
双层流动时，可见玻璃区有 3,865 个像素超过该阈值。

### 中庭回放

本机目录为 `20261214-043916-controller-refraction-0d9a1f`。
调度 6438 与 6440 在冷建管线时达到 137 秒时限。
调度 6441 使用相同的播放器、着色器、材质和原始相机。
它与调度 6420 的区别限于折射着色器构建结果。

原始分辨率下有 1,958 个像素的通道差超过一个色阶。
其中 1,692 个位于玻璃区。
全图 SSIM 为 0.838864，玻璃区为 0.611362。
左右栏板的高亮错位分别为 719 和 380 个像素。
前景漏色修正对该机位的高亮错位计数没有影响。

调度 6442 的 1080p 回放共 780 帧，舍弃前 300 帧。
GPU 和 CPU 工作时间 P95 分别为 9.567 和 5.346 毫秒。
与调度 6422 相比，GPU 增加 0.130 毫秒。
两组轨迹摘要相同，均在交互预算内。

## 环境反射保留率回归

`tests/python/test_scene_refraction_gpu.py --retention` 检验间接反射。
夹具使用金属度 1、粗糙度 0.25 的透明平面。
透射亮度为零，天空和相机保持固定。
依次将 `environmentRetention` 设为 0、0.25 和 1。

三档中心区 RGB 均值应递增，相邻档差超过一个色阶。
最高档同时停用无绑定资源、计算蒙皮和并行录制。
两条路径的中心区逐通道最大差不得超过一个色阶。
`--quality multisample` 执行四倍多重采样复验。
