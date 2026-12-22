# 潮汐岬

`OceanCoast` 使用海面、物理大气、体积云与近岸浅水组件。固定相机面向岬角，画面左侧为外海，右侧为沙滩。资源生成器以固定种子创建三角网格、沙砾纹理、玄武岩纹理和粗糙度贴图。运行环境需要 Python、NumPy 和 Pillow。

## 运行

在 `Project/AzureRender` 下执行以下命令，生成场景依赖的 `assets/shore.gltf`。生成器校验已有文件的内容。使用 `--stage` 指向新的受管目录时，生成器会同时写入独立启动所需的工程文件和资源描述。

```powershell
python -B projects/OceanCoast/generate.py --stage projects/OceanCoast
build/ninja-msvc-release/AzurePlayer.exe --project projects/OceanCoast/project.azureproject --width 1920 --height 1080
```

## 风化礁石

生成器默认创建玄武岩、湿页岩和石英。
拍摄近景时可用 `--weathered-rocks` 选择风化礁石。
两种网格共用布景种子、石块分布和沙滩底床。
各自使用独立目录，便于在相同机位比较水面。

[风化礁石生成器](rock_surface.py)按石块大小和位置分配网格密度。
索引网格在相邻面之间共享法线，底面单独展开。
顶面和侧壁共用矿物颜色、粗糙度和切线空间法线贴图。
模型的 `asset.generator` 字段记录生成器版本。

```powershell
python -B projects/OceanCoast/generate.py --stage "$run/coast" --weathered-rocks
python -B tests/ocean/check_beach_profile.py
```

`$run` 指向已登记的[任务目录](../../docs/development/artifact-retention.md)。
检查覆盖沙滩起伏及风化网格的索引、朝向、接缝和法线。

## 底床与风向

场景以米为单位，Y 轴向上，静水面在 Y = 0。向岸方位从世界坐标 +X 朝 +Z 增大。

潮汐岬的向岸方位为 67.22 度，主风向为 18 度。
斜向来浪同时产生向岸通量和沿岸通量。
底床高度与水面共用关卡中的坡度、偏移和弯曲参数。

## 近岸浅水参数

将 `azure.shoreline` 与 `azure.ocean-surface` 挂在同一节点。底床需要写入不透明颜色和深度。设置正坡度时，地形生成器和水面顶点使用同一条岸线。坡度为零时可在任意不透明底床上使用浅水着色。

| 属性 | 含义 |
| --- | --- |
| `enabled` | 启用近岸浅水。 |
| `depthMeters` | 浅水影响随深度逐渐衰减至零的上限，单位为米。 |
| `foamStrength` | 碎浪与回流的泡沫覆盖倍率。 |
| `bottomVisibility` | 底床受光颜色的透射权重，范围为 0 至 1。 |
| `swashPeriodSeconds` | 正坡岸上控制湿沙排水和残沫存留，零坡度时为迎浪周期。单位为秒。 |
| `beachGrade` | 沿向岸方向每米升高的米数。 |
| `landwardDegrees` | 指向陆地的方位角，单位为度。 |
| `shorelineOffsetMeters` | 岸线沿向岸方向的平移距离，单位为米。 |
| `runupMeters` | 正坡岸上冲区的陆侧终点，单位为米。水膜在终点前逐步排出。 |
| `primaryBend`、`secondaryBend` | 沿岸正弦弯曲的振幅、波长和初相。单位依次为米、米和弧度。 |

## 水面位移与底床

`shore_distance` 和 [顶点着色器](../../shaders/features/ocean/ocean_swash.glsl) 都先将水平坐标投影到向岸与沿岸方向。两组弯曲量只取决于沿岸距离。正的有符号距离指向陆地，乘以坡度得到平均底床高度。沙脊和细砂起伏叠加在平均底床上。

启用坡岸时，短浪频谱和长涌浪使用相同的传播相位 `k·x − ωt`。风向给出主浪的传播方向，次浪方向相对于风向设置。方向分布指数下限为 12，用于近似波列接近浅滩时的方向收拢。泡沫历史按正向时间平流和衰减。

水面接近岸线时先衰减水平轨道位移，并按水深限制浪谷。
[浅水计算](../../shaders/features/ocean/ocean_shore.comp)在外缘接收同一时刻的长波和水平通量。
水深和通量沿底床推进，水线随实际水深往返。
短风浪在浅水中继续影响法线。

迎岸流受压缩时产生碎浪，表层白沫向浪头前方漂移。
余沫按局部流速平流，在退水时随回流散开。
水膜退去后，湿润度控制沙滩的漫反射和粗糙度。

浅水折射按局部水深估算光程，再按折射方向上的床面高差校正落点。采样时剔除水面以上和跨越深度突变的颜色。屏幕外及遮挡处根据当前像素的底床颜色和池水散射估算。礁石附近的接触白沫随局部破浪和余沫消退。

## 礁石与浅水

`foreshore` 节点上的 `azure.shore-obstacle` 让静态网格参与阻流。
岸线组件仍挂在海面节点上。两种礁石网格均可使用同一套配置。
在其他关卡中，将以下组件加入需要阻流的静态网格节点。

```json
{
  "azure.shore-obstacle": {
    "type": "azure.shore-obstacle",
    "version": 1,
    "data": { "enabled": true }
  }
}
```

浪头在高石迎水侧受阻并产生白沫，水流沿石缘分开。
水位足够高时，水膜可以越过低石。
退水时石缝逐渐露出，残留的泡沫随回流消散。
关闭 `enabled` 可在保留相同模型、光照和相机的条件下对照阻流效果。

## 验证与适用范围

更改岸线参数后，在新目录重新生成底床。使用 `python -B tests/ocean/check_beach_profile.py` 检查直岸和弯岸的距离连续性。测试还会检查沙滩三角形重心的起伏是否落在水膜几何覆盖范围内。

该模型适用于单一主坡向的沙滩。
沿岸计算区随相机移动，全长 102.4 米，两端平滑过渡至局部海面。
水动力底床包含主坡、两组弯曲以及标记网格的不透明上表面。
本场景单格约为 0.144 米 × 0.2 米，细小石子和窄缝可能合并。
单层高度场无法表示悬洞下的流动、移动刚体和三维飞溅。
浮体采样仍使用远海模型，掠水视角下的折射范围受遮挡限制。

浅水场的[资源与时间规则](../../src/render/features/ocean/README.md)适用于所有正坡岸。
回读用例见[坡岸波浪传播](../../tests/ocean/shore-propagation.md)。
