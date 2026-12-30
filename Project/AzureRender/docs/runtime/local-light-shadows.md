# 局部光动态阴影

## 使用范围

`point` 和 `spot` 光源通过节点上的 `azure.object-shadow` 组件启用投影。
灯具几何放在独立节点，光源节点的 `resourceId` 留空。
按帧筛选启用的灯，采用世界空间的位置和方向。影子只衰减对应灯的入射能量。
接收面和角色使用同一套光源筛选与材质采样。
[风格化材质](stylized-toon-material.md)按 `receiveLocalShadows` 决定是否使用局部阴影可见性。
该开关随绘制常量提交，保持灯光和阴影页共享。

组件版本为 1，参数范围见[组件定义](../../src/ecs/ObjectShadow.hpp)。

| 字段 | 单位和含义 |
| --- | --- |
| `atlasPage` | 8 为自动分配，0 至 7 为显式页号 |
| `localNear` | 米。正值须小于灯光半径。缺省或零按半径计算，聚光灯为 1/32，点光源为 1/128 |
| `normalBias`、`lightBias` | 沿受光侧法线和朝向光源的世界空间偏置，单位为米 |
| `filterRadiusX`、`filterRadiusY` | 九点过滤的纹素间距，两项均为零时单点比较 |

片元着色在透明裁剪和逐灯分支之前，使用世界坐标的屏幕差分求三角形接收面。材质明暗仍使用平滑法线或法线贴图。
接收面退化时使用顶点法线。投影深度沿接收平面的纹理坐标呈仿射变化。每个深度样点使用它的纹素中心和接收面法线计算深度差。
修正只沿靠近灯光的方向生效，比较时保留一个 D16 量化单位。单点和九点过滤遵循同一规则。
光源偏置按世界单位单独计算，图集分辨率变化时保留源值。

远平面取灯光半径。灯具附近的遮挡物应位于近平面之外。
聚光灯的外半角须小于 1.5707 弧度。

## 投影与资源

[聚光灯](../../src/render/local_shadows/SpotShadow.hpp)按外半角构造正向深度透视矩阵。
[点光源](../../src/render/local_shadows/PointShadow.hpp)每灯一页，将六个面按 3 列 2 行放置。
面顺序为 +X、−X、+Y、−Y、+Z、−Z。每面 341 像素见方，保留一圈保护边。
视锥按过滤半径扩展。深度写入与采样使用相同的朝向和投影。
[比较采样](../../shaders/local_light_shadow.glsl)按偏置后向量的最大绝对分量选面。分量相等时按 X、Y、Z 顺序选取。
每个采样点都限制在选定面内部，16 位深度比较留出一级量化余量。

[场景准备](../../src/scenes/mesh/ObjectShadowBindings.cpp)按稳定标识匹配聚类后的灯。
接收掩码低两位保留表面与角色开关，高位保存从 1 开始的记录索引。
对象记录布局为第 2 版。接收参数前三个分量保存局部光位置，第四分量为带符号的半径。
正值表示聚光灯，负值表示点光源，零表示对象投影。
三类投影共用八个 1024 像素见方的图块。深度图集首次使用时分配 16 MiB。
设备须支持对应深度格式、采样资源和图集尺寸。
页号冲突、容量不足与参考对象可见性专用通道冲突均报告错误。

[绘制阶段](../../src/scenes/CharacterShadowFeature.cpp)从帧快照读取实例包围盒。
灯光范围内的蒙皮实例按当前姿态变形并参与深度绘制。
[采集报告](../../src/scenes/mesh/MeshCapture.cpp)的 `shadowSubmissions.runs` 记录已提交的连续帧组。
`filter` 是主光过滤方式，`objectMask` 是物体投影页掩码。`lights` 记录局部光标识、页号和每页视图数。
最多保留 32 组，后续帧计入 `overflowFrames`。取消提交的帧不参与统计。

## 验证

使用 [公开平面夹具](../../archive/npr_room/local_shadows/spot_lab.py)。
运行目录须独立，播放器和资源目录须来自同一构建。

```powershell
python -B -m tools.npr_room.local_shadows.spot_lab $player $resources $output
```

调度 6554 构建播放器。调度 6560 通过[四项原生检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/native-tests.log)。
[投影夹具](../../archive/npr_room/local_shadows/spot_lab.py)关闭投影时，两侧取样亮度均为 131.98。
右侧遮挡和左侧遮挡分别使对应区域降到零。
中央亮度均为 152.42。该夹具独立检查三个静态位置配置。
[室内持杯实测](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-verified/held.png)使用 1280 × 720 分辨率。
[动作收据](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-verified/trace-summary.json)覆盖 441 帧。
杯底显隐的同步结果只用于验证道具状态。

## 参考

参考 [Filament 的灯光投影与图集边界](https://github.com/google/filament/blob/e0f90eb519105fa148c750c0f771fce2404043ed/filament/src/ShadowMap.cpp)。
该源码采用 [Apache 2.0 许可](https://github.com/google/filament/blob/e0f90eb519105fa148c750c0f771fce2404043ed/LICENSE)。
本实现采用项目的对象图集、正向深度与帧快照，独立编写投影和采样逻辑。

## 室内补光复验

[补光工具](../../archive/npr_room/local_shadows/desk_fill.py)从独立工程读取关卡。
该次实验使用 `coupled-stage`，输入摘要见[工程锁](../../build/runs/20261214-090835-room-light-alignment-7d5327/coupled-lock.json)。
输出路径须指向新文件。控制组与实验组只切换补光的投影开关。
时段脚本负责光源启停，主灯和补光强度保持原值。

```powershell
python -B -m tools.npr_room.local_shadows.desk_fill $level $control --control
python -B -m tools.npr_room.local_shadows.desk_fill $level $candidate
python -B -m unittest tools.npr_room.local_shadows.test_desk_fill
```

主灯的外半角为 0.66 弧度，伸手路径位于光锥外。
补光向下照射，内外半角分别为 1.3、1.5 弧度。
补光半径为 1 米，近平面为 31.25 毫米。
轴向深度 0.45 米处，每个纹素横跨约 12.4 毫米。
法向偏移按入射余弦绝对值的补数缩放，上限为 26 毫米。
朝灯偏移为 8 毫米，采样间距为 0.375 纹素。
接触距离小于偏移量时可能漏光。杯底保留独立近影。

### 接收面与条纹

调度 6568 至 6570 固定机位，去除杯子与杯底遮挡。
只替换身体、外套和内衫的姿态。
第 40 与 234 帧对应 0.667 和 3.90 秒。
点光补光与关闭投影的聚光补光在纸面、袖口和桌前取样框内逐像素一致。

[测量脚本](../../build/runs/20261214-133116-room-native-contacts-dacbc8/measure.py)取横坐标 256 至 383，纵坐标 576 至 639。
关闭投影时，两姿态的通道差均不超过 1。
每个姿态取关闭减开启的 RGB 均值，再取伸手减持杯。
[两次采样](../../build/runs/20261214-133116-room-native-contacts-dacbc8/shadow-measurements.json)按相机射线的最近交点归类。
接收面候选包括桌面、键盘和鼠标。边界保留未命中数。

| 采样 | 差值大于 3 | 桌面 | 键盘 | 未命中 | 差值小于 −3 | 椅背变化 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 条纹样本 `repeat-40-on` | 1144 | 1117 | 25 | 2 | 0 | 0 |
| 伸手 `repeat-40-bias` 与持杯 `repeat-234-bias` | 1103 | 1076 | 25 | 2 | 0 | 0 |

袖子取横坐标 567 至 609，纵坐标 485 至 514。
亮度垂直二阶差分取绝对值的均值。
关闭投影为 0.652，条纹样本为 2.654，候选为 0.721。
姿态差分仅验证两个固定姿态的遮挡变化。

### 完整场景

调度 6571 在 50.25 秒内完成[独立工程](../../build/runs/20261214-090835-room-light-alignment-7d5327/filtered-stage/project.azureproject)复验。
[工程锁](../../build/runs/20261214-090835-room-light-alignment-7d5327/filtered-lock.json)与[播放器及取图收据](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-filtered/result.json)记录输入指纹。
[伸手](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-filtered/reach.png)、[持杯](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-filtered/held.png)与[放回](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-filtered/returned.png)使用同一主机位。
[动作收据](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-filtered/trace-summary.json)中 441 帧道具状态均匹配。
主视角杯底部分被键盘遮挡，近影与动态投影在该处重叠。
毫米级接触间隙仍需独立侧视验证。衣层限制见[布片接触](cloth-contact.md)。

## 房间合并配置

[房间装配工具](../../archive/npr_room/local_shadows/room_candidate.py)从正式工程读取关卡和资产锁。
[配置](../../archive/npr_room/local-shadows.json)的 `roomCandidate` 固定输入和输出摘要。
夜间桌面使用向下的宽角聚光灯。上方点光源照亮灯罩和人物。
两盏灯共用补光节点，时段脚本统一控制启停。
主灯、桌面遮挡与环境照明沿用正式工程数据。

补光范围按灯位的相对坐标计算。分界沿 `y + 0.5z = −0.195` 米布置。
两个影响区域沿该轴重叠 0.26 米。各自的衰减区宽 0.20 米。
衰减阈值为 0.8，权重按边界距离的平方计算。
分界处每盏灯的权重均为 0.4225。

装配需要正式工程目录、受检工程目录和两个独立输出目录。
首次装配指定正式清单和支持聚光投影的播放器。
播放器同级的 `resources/shaders/` 提供配套着色器。
复用受检运行目录时，提供新的候选目录即可。

```powershell
python -B -m tools.npr_room.local_shadows.room_candidate $base $reviewed $bundle $output --pair-from $manifest $player
python -B -m unittest tools.npr_room.local_shadows.test_room_candidate tools.npr_room.local_shadows.test_desk_fill
```

工具在临时目录内生成工程锁、完整清单和运行文件。
[发布校验](../../archive/npr_room/publish_room.py)通过后才生成候选目录。
输入摘要、补光参数或运行资源不匹配时，装配报告错误。
本地清单包含运行目录路径。不同目录各自生成清单和工程锁。

[独立清单复核](../../build/runs/20261214-162114-room-c1-merge-54d248/recheck.json)覆盖 3411 项资产。
按配方重建关卡后，资产、播放器和资源摘要一致。
候选工程只替换 `room.azurelevel` 与 `heroine/jacket.glb`。
[回退记录](../../build/runs/20261214-162114-room-c1-merge-54d248/rollback.json)保留正式入口和影片的摘要。

### 灯罩与前襟测量

[固定姿态对照](../../build/runs/20261214-162114-room-c1-merge-54d248/colors.json)使用相同播放器和着色器。
灯罩取横坐标 90 至 220、纵坐标 185 至 239。
亮度按截图红、绿、蓝三个通道的加权和计算。
各通道系数依次为 0.2126、0.7152 和 0.0722。

点光源的灯罩平均亮度为 103.83，向下聚光灯为 61.09。
聚光灯在关闭投影和两组投影参数下均为 61.09。
该处暖光损失来自光锥覆盖范围。

前襟取横坐标 700 至 757、纵坐标 490 至 506。
分界强度采用相邻两行的亮度差绝对值。

| 持杯主视角 | 灯罩亮度 | 脸部亮度 | 颈部亮度 | 前襟亮度差第 95 百分位 |
| --- | ---: | ---: | ---: | ---: |
| [6604 正式工程](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-base/held.png) | 102.24 | 94.45 | 122.57 | 1.26 |
| [6609 向下聚光](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-merged/held.png) | 52.05 | 89.88 | 114.47 | 1.93 |
| [6619 硬分界](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-split/held.png) | 99.73 | 94.49 | 121.22 | 10.19 |
| [6626 平滑衰减](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-smooth/held.png) | 99.73 | 94.45 | 121.21 | 1.26 |

调度 6626 在 RTX 4060 Laptop GPU 上使用 1280 × 720 主视角。
[实机收据](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-smooth/result.json)记录截图前后的动作时间。
持杯时脸部与杯子取样框均与正式图逐像素一致。
颈部取样框的 RGB 平均绝对差为 1.32。

[伸手图](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-smooth/reach.png)的袖面亮度二阶差分均值为 0.564。
完整工程使用活动角色、道具与界面。固定姿态的 0.721 属于独立光照测量。
[动作收据](../../build/runs/20261214-162114-room-c1-merge-54d248/entry-smooth/trace-summary.json)记录 441 帧，杯子和近影状态错配为零。
[房间专项测试](../../build/runs/20261214-162114-room-c1-merge-54d248/smooth-suite.log)通过 152 项。
