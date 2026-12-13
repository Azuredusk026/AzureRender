# 潮汐岬

`OceanCoast` 使用海面、物理大气、体积云与近岸浅水组件。固定相机面向岬角，画面左侧为外海，右侧为沙滩。资源生成器以固定种子创建三角网格、沙砾纹理、玄武岩纹理和粗糙度贴图。运行环境需要 Python、NumPy 和 Pillow。

## 运行

在 `Project/AzureRender` 下执行以下命令，生成场景依赖的 `assets/shore.gltf`。生成器校验已有文件的内容。使用 `--stage` 指向新的受管目录时，生成器会同时写入独立启动所需的工程文件和资源描述。

```powershell
python -B projects/OceanCoast/generate.py --stage projects/OceanCoast
build/ninja-msvc-release/AzurePlayer.exe --project projects/OceanCoast/project.azureproject --width 1920 --height 1080
```

## 底床与风向

场景以米为单位，Y 轴向上，静水面在 Y = 0。顺岸方向的弧线与沙脊由 `beach` 函数生成，岸法线方向的有符号距离近似为 `0.92 * (z + 0.42 * x)`，正值朝陆地。主滩坡度约为 0.11，近海 6 米范围的静水深度约为 0 至 0.7 米。主风向为 68 度，沿 XZ 平面上的单位向量 (0.375, 0.927) 吹向岸边。

## 近岸浅水参数

将 `azure.shoreline` 与 `azure.ocean-surface` 挂在同一节点。底床需要写入不透明颜色和深度。着色器从相机沿视线重建底床，用水面与底床的垂直高度差估算水深。邻域法线朝上的连续缓坡显示浅滩，陡峭礁壁使用接触泡沫。开阔深水使用远海模型。

| 属性 | 单位与含义 |
| --- | --- |
| `enabled` | 启用近岸浅水。 |
| `depthMeters` | 浅水影响随深度逐渐衰减至零的上限，单位为米。 |
| `bottomVisibility` | 底床受光颜色的透射权重，取值范围为 0 至 1。 |
| `foamStrength` | 碎浪与回流的泡沫覆盖倍率。 |
| `swashPeriodSeconds` | 迎浪相位周期，单位为秒。 |

浅滩波速采用参考水深对应的浅水波近似。屏幕空间估算依赖首个可见底床命中点，视角贴近水面时，底床遮挡和投影拉伸会影响岸线细节。近岸参数控制光学和碎浪表现。海浪位移与浮力由海面模拟负责。
