# 海洋浮标与水下观测站

从编辑器打开[海洋浮标工程](project.azureproject)。
[水上关卡](assets/ocean.azurelevel)是默认入口，适合查看浮力、反射、接触白沫和吃水线。
在项目资源中打开[观测站关卡](assets/underwater.azurelevel)，进入播放模式即可随相机下潜。
相机与探照灯由[镜头脚本](assets/dive.lua)驱动。脚本播放一次，结尾停在仰视浮标的机位。

[实拍与验片](../../tests/ocean/sky-edit.md#连续下潜)提供单帧定位、同一时刻的渲染对照和独立近景。
可分别查看珊瑚、岩面、海星、沙沟、相机和鱼群。近景保留原关卡的水体与生物动画。
鱼群和沙沟各有六秒固定机位短片。点击“查看照片”可切回同机位原图，再点击原图即可放大。

## 工程与资产

海天系列共三个工程、四个关卡。十四项逻辑资产包括四个关卡、六个模型、三个脚本和一份动画图。
以各工程的 `.azmeta` 为计数单位。模型内嵌图像随模型分发，镜头配置和生成程序单列。

| 工程 | 关卡标识 | 内容资产 | 节点数 |
| --- | --- | --- | --- |
| [远海](../OceanClouds/project.azureproject) | `ocean-clouds` | 拍摄时挂载 `solar-cycle.lua` | 4 |
| [海洋浮标](project.azureproject) | `ocean-clouds-buoy` | `navigation-buoy.gltf` | 5 |
| 海洋浮标 | `ocean-observatory` | 共享浮标、观测设备、锚链、海草、鱼群、两条脚本和动画图 | 71 |
| [潮汐岬](../OceanCoast/project.azureproject) | `ocean-coast` | 由 [generate.py](../OceanCoast/generate.py) 生成的 `shore.gltf` | 5 |

两关通过同一个 `assets:/navigation-buoy.gltf` 加载 07 号浮标。
两关共用主风向 −16°、风速 7 米每秒、波高参数 1.75 米和参考水深 35 米。
涌浪强度为 0.38，短波衰减尺度为 4.5 厘米。
水上关卡与观测站的太阳高度角分别约为 17° 和 24°。
下潜期间太阳方向固定，观测站的天光强度为 1.68。相机从浮标侧前方靠近，入水前逐步减弱升沉跟随。
观测站所在的玄武岩台是水中局部高地。远海波谱的参考水深与岩台高度各自独立。
观测站在海面节点上启用[水体介质](../../docs/runtime/environment-features.md#水体介质)，相机可以双向穿过变形的浪面。

## 礁岩与设备

[海床](reef_bed.py)以沙沟分隔两侧岩架。沙纹随水流分叉，基座周围保留回流冲刷区。
玄武岩的裂隙、磨圆面和崩积石块与沙面相接。贝壳、碎砾和海星散布在沟底。
[礁区生物](reef_life.py)包括脑纹珊瑚、盘状珊瑚、鹿角珊瑚、海扇和管海绵。
[模型检查](../../tests/ocean/test_station.py)直接在导出的三角面上核对 57 处群落的附着位置。

110 株褐藻、带状海草和羽状绿藻各自从岩面或沙地生长。
[动画图](assets/ocean-motion.json)循环播放模型的第一个片段。
海草每九秒完成一次摆动。根部保持固定，弯曲幅度随叶高增加。

水下相机有防护笼、观察窗、外接线和换能器。独立标杆保留十厘米主刻度。
探照灯架在沙沟另一侧。相机、标杆和灯头各有压载座，中央留出系泊位置。

## 黄尾鱼群

[鱼群脚本](assets/school.lua)按 Boids 规则，以固定步长计算 18 条鱼的分离、对齐与凝聚。
相互接近的邻鱼按 0.12 秒后的预测间距转向。游离时按当前间距判断。
相邻个体在 1.7 米内互相影响。各条鱼读取同一步的邻鱼位置和速度，再统一移动。
礁缘环流引导鱼群通过沙沟。靠近相机、设备和活动链环时，按 0.48 秒后的预计位置提前转向。
鱼群转弯时继续向前游动。各个体的巡游速度在每秒 0.45 至 1.79 米之间。

[黄尾鱼](reef_fish.py)局部朝向为正 X，原始体长约 42 厘米。
各实例使用不同的尺寸和动画起点。摆尾周期为 0.52 秒，胸鳍与尾柄分别蒙皮。
[脚本预演](../../tests/ocean/check_shoal.py)读取 Player 同目录的 Lua 库，检查避让和重播。
[运行时测试](../../tests/SystemCompositionTests.cpp)另外检查真实链形和两关往返。

## 灯光与投影

`searchlight` 节点定义实际灯位和聚光灯投影。[体积光](../../docs/architecture/water-medium.md#体积光)读取同一张阴影图。
灯头的发光玻璃与投光强度可以分别调整。太阳经过海面折射，云影会使水中的光柱变暗。
把介质的 `diagnostic` 设为 5、6、7，可分别观察水中入散射、岩台焦散和海雪。
设回 0 恢复正常画面。焦散图以暖色表示聚光，蓝色表示散光。

[波面聚光](../../docs/architecture/water-medium.md#波面聚光)参考深度为 10.7 米，强度为 1.8。
在沙沟和基座附近，光纹随海面压缩和折射聚集。夕阳落到地平线下时，太阳焦散停用。
海雪每立方米约 1.9 个，缓慢向右下方漂移。
将 `volumeDensity` 设为 0 可去除岩台附近的悬沙，保留基础水体与海雪。
宽辉光、暗角与离焦半径分别由 `wideGlow`、`vignette` 和 `defocusPixels` 控制。

[同帧对照](../../tests/ocean/capture_variants.py)可逐项关闭聚光灯、体积散射与投影。
加入 `--coaxial` 可把相机放在灯头正前方，检查回散和迎光视野。

## 下潜路线

以平均水面为零，竖直向上为 Y 轴，长度单位为米。
按每秒 60 步运行，预热 36 步。随后 24 秒使用连续模拟时间。

| 秒 | 取景 |
| --- | --- |
| 0 至 4 | 接近航标号、护圈与吃水线 |
| 4 至 6 | 穿过波面，回看水下吊环 |
| 6 至 14 | 沿锚链下潜，看见玄武岩台 |
| 14 至 20 | 沿岩架横移，观察黄尾鱼群穿过灯束和锚链前方 |
| 20 至 22 | 由岩台抬头，沿链条仰望浮标 |
| 22 至 24 | 透过斯涅尔窗观察天空、浮标与水面全反射 |

镜头在平均水面上下各半米的范围内停留约 0.37 秒，第 5 秒前下潜至两米。
片尾垂直视场角扩大到 115°，视轴距正上方约 2.1°。水体折射率为 1.333，平面临界角约为 48.61°。
`windowSlopeScale` 取 0.2，减小远处浪面光学法线的起伏，保留窗沿波纹。

水上关卡只运行浮力和相机。观测站另用[端点跟随系统](../../docs/runtime/system-composition.md)。
10.8 米锚链由 45 个交替旋转的链环组成，节距为 24 厘米。
两端分别绑定浮标底环和岩台锚点。浮力更新后，各连接点沿合力方向受力。
每个固定步分三次计算惯性、阻尼和节距约束，链身随浮标运动逐步弯曲和回摆。
链节碰撞和链条对浮标的反作用力在模拟范围外。

## 影片与验片

[复拍工具](../../tools/observatory_film.py)在工程副本中指定观测站为入口。
整段使用一次 Player 会话，浮力、海浪、灯光和相机共用模拟时间。
正片为 1920 × 1080、每秒 60 帧，共 1,440 帧。模拟帧号等于正片帧号加 36，两者均从零起算。

按[连续下潜](../../tests/ocean/sky-edit.md#连续下潜)生成影片、关键帧和验片页。
用浏览器打开 `Observatory.html`，可逐帧看水线、切换同机位对照和导出标记。
约第 4 秒镜头穿过浪面，第 16 秒可观察仪器投影，最后两秒可查看斯涅尔窗。
影片时间戳与[实机帧预算](../../docs/runtime/environment-features.md#海天短测复算)分开核验。

## 生成与核对

使用带有 NumPy 和 Pillow 的 Python，在引擎根目录运行。
将 `$out` 指向当前受管任务中的独立输出目录。

```powershell
python -B projects/OceanCloudsMesh/buoy.py --output "$out/navigation-buoy.gltf"
python -B projects/OceanCloudsMesh/buoy.py --flat-normal --output "$out/flat.gltf"
python -B projects/OceanCloudsMesh/station.py --output "$out/station"
python -B projects/OceanCloudsMesh/reef_fish.py --output "$out/yellowtail.gltf"
python -B tests/ocean/check_shoal.py build/ninja-msvc-release/lua.dll
```

[浮标生成器](buoy.py)为红白漆、反光条、橡胶、金属件和灯罩生成一套带切线的 UV 图集。
基础色、切线空间法线、金属度与粗糙度三张图各为 2048 × 2048，灯罩另有 256 × 256 的自发光遮罩。
平法线版本只替换法线图，适合同机位同帧对照。
[观测站生成器](station.py)导出 `station.gltf`、`chain-link.gltf` 和 `meadow.gltf`。
侧湾保留距校准机位 2、7、15 米的红色标板。
数值和实拍记录见[礁区验收](../../docs/acceptance/ocean/2026-12-25-reef-observatory.md)。
