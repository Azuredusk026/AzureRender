# 衣片接触投影

## 引擎接口

[原生求解器](../../src/animation/cloth/PanelContacts.hpp)接收米制姿态、逆质量、边和接触对。
同一网格可将固定衣片作为活动衣片的支撑面。
不同网格可将内层作为外层的支撑面。
三角形顶点绕序确定朝外方向，点面约束的支撑顶点逆质量为零。
调用者持有网格和姿态。每次求解只分配本次迭代的乘子和位置。
结果包含位置、活动约束数和最大残余侵入量。

求解按姿态更新支撑面的有向距离和三角形重心坐标。
扩展位置动力学约束按时间步长的平方缩放柔度。
接触乘子保持非负，边长约束以输入姿态为基准。
迭代交替遍历边的方向，单点修正受位移上限约束。
退化三角形跳过，非法索引与非有限姿态报错。

边接触将两条线段投影到支撑面的切平面。
投影交点在两条边的内部时，求解器固定该姿态的插值权重。
四个端点按逆质量和插值权重分摊法向修正。
平行线段与端点相交由调用方另行处理。
求解器处理单帧输入。连续扫掠与任意曲面碰撞仍待验证。

## 内容工具

构建 `AzurePanelContactTool` 和 `AzurePanelContactTests`。
[命令行入口](../../tools/cloth/PanelTool.cpp)支持两种标准输入格式。
首行依次写入版本、点数、边数、接触对数、帧数和步长。
随后写入间隙、接触范围、位移上限、两种柔度及迭代数。
逆质量、边端点、接触对和各帧坐标依次排列。
每个接触对由活动点编号和三个支撑点编号组成。
版本 1 使用上述格式。版本 2 在迭代数后附加边接触对数。
点面接触对之后写入外层边两端及支撑三角形的三个编号。
支撑三角形前两点构成接触边，第三点给出朝向。
每帧输出活动约束数、最大残余量和活动点的位移。

[室内工具](../../tools/npr_room/cloth/bake_panels.py)从[配方](../../tools/npr_room/cloth/panels.json)读取网格指纹和衣片种子。
工具沿三角形邻接关系扩展衣片，按绑定位置合并接缝副本。
每帧将接触位移变换回绑定空间，再投影到既有形变轨道。
轨道超出位移范围时，对同一顶点的各个系数等比缩放。
接触模式为 `edge` 时，外层种子三角形提供待检边。
`includeSeams` 将共享焊点的邻面纳入同一组种子。
焊接点与相邻衣片的修正依次检查三种相交次数。
筛选采用形变权重的峰值帧，交付复核使用完整轨迹。
形变轨道仍为 20 个校正目标，同帧最多激活两个。
播放器使用既有形变和蒙皮通道。

```powershell
python -B -m tools.npr_room.cloth.bake_panels $assets $trace $tool $output
python -B -m tools.npr_room.verify_room_sleeve $candidate $trace $report --clip 8 --frames 441 --layers --baseline $baseline
```

## 持杯动作验证

调度 6564 通过原生投影与异常输入测试。
[重复生成](../../build/runs/20261214-133116-room-native-contacts-dacbc8/roundtrip.log)的求解和筛选耗时 14.09 秒。
输出摘要为 `d88dc3ca266bea8b996f305b4085ecb27ca50ea993df0a536da189d7352c253a`。
[独立工程](../../build/runs/20261214-090835-room-light-alignment-7d5327/coupled-stage/project.azureproject)和[工程锁](../../build/runs/20261214-090835-room-light-alignment-7d5327/coupled-lock.json)保留在本地。
调度 6559 使用 [持杯图](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-verified/held.png)和[起杯图](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-verified/lift.png)。
持杯的取图请求覆盖第 3.883 至 3.967 秒。

| 441 帧同轨迹测量 | [原网格](../../build/runs/20261214-133116-room-native-contacts-dacbc8/original-on-verified-check.json) | [接触候选](../../build/runs/20261214-133116-room-native-contacts-dacbc8/verified-check.json) |
| --- | ---: | ---: |
| 外套自交对次 | 107532 | 106251 |
| 外套与身体相交对次 | 104976 | 104442 |
| 外套与内衫相交对次 | 155919 | 155777 |
| 反向法线次数 | 1295 | 1295 |
| 最大单步位移（毫米） | 20.66054 | 20.66054 |

翻面、穿椅和接缝间隙均为零。
[交叉复算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/pair.log)在两组固定骨骼轨迹上均通过逐项检查。
独立启动的最大单步位移仍有 0.00428 毫米差异。
受检边与活动修正点的交集为空。
跨启动比较保留该项失败记录。

[第 3.90 秒的投影](../../build/runs/20261214-133116-room-native-contacts-dacbc8/verified-visibility.json)记录肘部零像素、袖口 11.99 像素、肩领 41.69 像素。
[原轨迹的同姿态复算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/coupled-visibility.json)记录肩领 41.50 像素。
投影仅计算身体、外套和内衫。
[校正前的交线](../../build/runs/20261214-090835-room-light-alignment-7d5327/joint-visibility.json)中，肩领框为 78.63 像素。
动态交线仍可见，视觉验收待定。
室内渲染线按接缝覆盖范围复验衣层接触与轮廓。

## 参考

约束形式参考 [PositionBasedDynamics 的 XPBD 距离求解](https://github.com/InteractiveComputerGraphics/PositionBasedDynamics/blob/10a70bc146a97873dc3c8fef372f5217e010542e/PositionBasedDynamics/XPBD.cpp)。
该项目采用 [MIT 许可](https://github.com/InteractiveComputerGraphics/PositionBasedDynamics/blob/10a70bc146a97873dc3c8fef372f5217e010542e/LICENSE)。
本模块独立实现单向支撑、活动范围和形变轨道筛选。

## 肩领边接触复验

在第 3.90 秒，外套面 3002 的三个顶点投影均在内衫面 672 之外。
两条边穿过内衫面的边界，点面约束无法覆盖交点。
顶点 1076 和 1840 对应同一焊点，分别影响面 1777 和 3002。
[邻面检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/inspect-edge.py)按形变权重的峰值帧统计接缝两侧的相交。

[边接触配方](../../tools/npr_room/cloth/edge_panels.json)使用[补光工程](../../build/runs/20261214-090835-room-light-alignment-7d5327/filtered-stage/project.azureproject)的资产。
输入为调度 6571 的[固定步长姿态](../../build/runs/20261214-133116-room-native-contacts-dacbc8/cup-trace-filtered/pose-frames.jsonl)。
支撑面采用内衫，外套参与求解。内衫在这组输入中固定。
[轨道测试](../../tools/npr_room/cloth/test_panel_tracks.py)覆盖位移、接缝和异常输入。

```powershell
python -B -m unittest tools.npr_room.cloth.test_panel_tracks
python -B -m tools.npr_room.cloth.bake_panels $assets $trace $tool $output --recipe tools/npr_room/cloth/edge_panels.json
```

调度 6574 通过[原生双向与固定支撑测试](../../tests/cloth/PanelContactTests.cpp)。
[复现记录](../../build/runs/20261214-133116-room-native-contacts-dacbc8/seam-release.log)的求解与筛选用时 8.25 秒。
输出摘要为 `e472314180d4f6f7ba19e130f03907c5ce9d0db589236b76ecf883d6beb16fca`。
[输入版本 1 的输出](../../build/runs/20261214-133116-room-native-contacts-dacbc8/panel-release.log)与点面配方的模型逐字节一致。

调度 6578 验证[独立工程](../../build/runs/20261214-090835-room-light-alignment-7d5327/edge-stage/project.azureproject)和[工程锁](../../build/runs/20261214-090835-room-light-alignment-7d5327/edge-lock.json)。
[取图收据](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-edge/result.json)记录 35 项文件摘要校验及播放器指纹。
[伸手](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-edge/reach.png)、[持杯](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-edge/held.png)与[放回](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-edge/returned.png)均为 1280 × 720。
[道具收据](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-edge/trace-summary.json)覆盖 441 帧，状态错配为零。

| 同一轨迹上的检查 | [点面配方](../../build/runs/20261214-133116-room-native-contacts-dacbc8/filtered-live-check.json) | [边接触配方](../../build/runs/20261214-133116-room-native-contacts-dacbc8/edge-live-check.json) |
| --- | ---: | ---: |
| 外套自交对次 | 106251 | 106250 |
| 外套与身体相交对次 | 104442 | 103509 |
| 外套与内衫相交对次 | 155777 | 153997 |
| 反向法线次数 | 1295 | 1295 |
| 最大单步位移（毫米） | 20.65969 | 20.65969 |
| 最大二阶差分（毫米） | 10.40137 | 10.40137 |

[复算结果](../../build/runs/20261214-133116-room-native-contacts-dacbc8/livepost.log)记录翻面、穿椅、接缝间隙均为零。
两组轨迹中，身体和内衫相交次数均逐帧下降。
外套自交仅一帧减少一对，其余 440 帧持平。
调度 6571 的肩领交线为[点面组 41.55 像素](../../build/runs/20261214-133116-room-native-contacts-dacbc8/filtered-visibility.json)、[边接触组 12.88 像素](../../build/runs/20261214-133116-room-native-contacts-dacbc8/bound-visibility.json)。
调度 6578 对应[点面组 41.64 像素](../../build/runs/20261214-133116-room-native-contacts-dacbc8/filtered-live-visibility.json)、[边接触组 13.05 像素](../../build/runs/20261214-133116-room-native-contacts-dacbc8/edge-live-visibility.json)。
两次投影均取第 3.90 秒的骨骼姿态。

调度 6578 的袖口为 11.99 像素，肘部为零。
交线表示受检网格在相机中的投影长度。全片的交叉对次包括被遮挡区域。
交线统计只覆盖指定部位。腕部开口受源网格拓扑限制。
角色使用既有形变目标。运行时双向布料反馈仍待验证。

## 袖口截面检查

[开口检查工具](../../tools/npr_room/cloth/opening.py)用绑定空间位置合并接缝副本。
`boundary` 从种子顶点查找仅有一个邻面的闭合边环。
`section` 用最小二乘平面截取身体网格。
截面有多个连通分量时，采用距边环中心最近的截点所属轮廓。

[独立测试](../../tools/npr_room/cloth/test_opening.py)覆盖分离接缝、多截面和非闭合输入。
[房间专项回归](../../build/runs/20261214-133116-room-native-contacts-dacbc8/final-room-142.log)通过 142 项测试。
[室内复验脚本](../../build/runs/20261214-133116-room-native-contacts-dacbc8/crosssection.py)以外套顶点 1891 为种子，检查 14 条边。
[截面记录](../../build/runs/20261214-133116-room-native-contacts-dacbc8/wrist-section.json)使用米制坐标，均得到 24 条相连线段。
周长反映局部尺寸关系。接触距离还需按三角形表面另计。

| 输入 | 袖口内缘周长（毫米） | 身体截面周长（毫米） |
| --- | ---: | ---: |
| 绑定姿态 | 115.121 | 142.272 |
| 6578 第 3.90 秒 | 115.115 | 142.273 |
| 6578 全部 441 帧 | 106.382 至 115.121 | 142.272 至 143.085 |

[最近表面计算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/minimum.py)枚举身体的所有三角形，取面内投影和边界的最短距离。
[顶点记录](../../build/runs/20261214-133116-room-native-contacts-dacbc8/wrist-minimum.json)按最近面绕序区分两侧。
顶点 1889 在绑定姿态位于面 80 内侧 12.51 毫米。
第 3.90 秒对应 12.52 毫米，超出单次校正的 6 毫米上限。

[固定身体试验](../../build/runs/20261214-133116-room-native-contacts-dacbc8/wristcheck.log)以第 6578 批为基线。
[第 3.90 秒投影](../../build/runs/20261214-133116-room-native-contacts-dacbc8/wrist-visibility.json)的袖口交线为 11.78 像素。
平均绝对应变从 0.116609 增至 0.117676，该试验未通过。
独立工程保留第 6578 批的外套与全部验收上限。

复验前需明确袖口内衬与露肤面的边界。
室内渲染线在具备绑定姿态的开口适配后检查各动作的尺寸和轮廓。
全片检查仍包含相交、应变、法线、翻面、接缝、穿椅及跨帧位移。

## 腕部交线分类与绑定适配试验

`boundary_distances` 在焊接后的边图中执行多源广度优先搜索。
开边端点的距离为零，封闭分量记为 −1。
[交线明细](../../build/runs/20261214-133116-room-native-contacts-dacbc8/cuff-layers.json)按第 6578 批第 3.90 秒的九条交线逐一统计。
身体面 59、63、70、72 和 78 的顶点均与开边相隔至少一条边。

| 外套区域 | 面编号 | 三个顶点到开边的距离 | 条数 | 可见交线（像素） |
| --- | --- | --- | ---: | ---: |
| 翻折带 | 3025、3027、3028、3031 | 1、1、2 或 1、2、2 | 7 | 11.132 |
| 内衬 | 3071 | 0、1、1 | 2 | 0.860 |

[绑定适配试验](../../build/runs/20261214-133116-room-native-contacts-dacbc8/bind-fit.py)使用两个内圈的截面支撑线限制边的位置。
[位移记录](../../build/runs/20261214-133116-room-native-contacts-dacbc8/bind-audit.json)显示 28 个顶点移动，最大位移为 15.406 毫米。
最外圈位移为零，内缘周长为 157.378 毫米。
[独立核查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/fit-summary.py)验证人体、纹理坐标、权重、三角形和焊缝。

[第 3.90 秒的投影](../../build/runs/20261214-133116-room-native-contacts-dacbc8/fit-visibility.json)显示袖口和肘部交线为零，肩领为 13.05 像素。
[同轨迹检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/fit-check.json)记录身体相交 96123 对次、外套自交 107275 对次。
新增的 1025 对次全部位于活动区。
面 920 与 3069、922 与 3065、920 与 3065、920 与 3067 各新增 181 帧。

[原始边长复算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/fit-versus-source.json)覆盖 441 帧和 474 条受检边。
适配模型以自身为参考的平均绝对应变为 0.115979。
以原始边长为参考时，基线为 0.116609，适配组为 0.119437。
应变和自交两项未通过，适配模型留在独立目录中。

第 6578 批是肩领接触的模型输入。袖口适配数据仅作诊断记录。
室内渲染线按原始边长复核全动作，并保留完整开口与腕部交线。
[专项回归](../../build/runs/20261214-133116-room-native-contacts-dacbc8/final-room-143.log)覆盖 143 项检查。

## 袖口局部形变与厚度

[外层检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/wallcheck.json)取面 916、918、920、922、926 和 928。
第 6578 批有 209 帧发生外层与人体横交，共计 1851 对次。
全部 181 个新增内衬自交帧都在其中。
单独关闭接触面形变时，这六个面的身体横交为零。

[截面复核](../../build/runs/20261214-133116-room-native-contacts-dacbc8/skin-section.json)使用袖口内缘的最小二乘平面。
该平面与外层相交得到 28 段，与腕部相交得到 24 段。
沿每段皮肤截线等分为 16 份，采样至最近外层截线的距离。
外侧记负值。该值仅代表切面内的距离。

| 动作帧 | 343 | 348 | 421 | 234 |
| --- | ---: | ---: | ---: | ---: |
| 最小采样余量（毫米） | −6.066 | −6.968 | −5.267 | 2.921 |

[局部试验](../../build/runs/20261214-133116-room-native-contacts-dacbc8/interval-fit.py)以绑定适配组为输入。
六个外层面的八个焊点保留接触面形变的 20%。
[全程三角形净距](../../build/runs/20261214-133116-room-native-contacts-dacbc8/interval-data.json)在六个外层面与身体间最小为 1.065 毫米。
相同六面与七个受检内衬面之间最小为 2.536 毫米。

[投影检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/interval-contour.json)取身体与外套正向三角形的联合覆盖。
第 169、234、343、348、421 帧分别改变 179、4、97、125、67 个像素。
[动作复算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/interval-check.json)记录 1570 次翻面和 1367 次法线反向。
按原始边长计算的平均绝对应变为 0.1422564，候选未通过。

[应变下界工具](../../tools/npr_room/cloth/strain_bound.py)按帧计算各受检边的向量区间。
每个端点的每个分量均可独立保留零至全部位移。
向量区间到原点的最近与最远距离给出边长范围。
以原始边长到该范围的距离除以原始边长，得到应变下界。

该组 441 帧与 474 条边的平均下界为 0.116633281。
第 6578 批实测上限为 0.116608698。
结论限于该绑定适配组和八个焊点的局部轨道衰减。
其他绑定位形与过渡环需要独立检查。

## 绑定与接触轨道联合复核

[联合试验](../../build/runs/20261214-133116-room-native-contacts-dacbc8/joint-fit.py)覆盖开边、翻折环、外圈和过渡环的 56 个焊点。
求解同时调整绑定位置与既有接触轨道。
原模型中可能影响投影轮廓的外圈顶点受相机射线约束。
[关键姿态](../../build/runs/20261214-133116-room-native-contacts-dacbc8/joint-key.json)包括绑定姿态及第 343、348、421、234、169 帧。

[全程检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/joint-check.json)记录 1865 次翻面、108165 对次自交。
活动范围变化使受检边从 474 条扩展到 562 条。
[固定边集复核](../../tools/npr_room/cloth/strain_bound.py)的 `compare_strain` 接收同一组原始边和绑定坐标。
两组输入须按相同时间和顶点顺序排列。

[6571 轨迹](../../build/runs/20261214-133116-room-native-contacts-dacbc8/original-filtered-joint.json)与[6578 轨迹](../../build/runs/20261214-133116-room-native-contacts-dacbc8/original-edge-joint.json)均以原始 474 条边复算。
两组平均绝对应变均为基线 0.116609、联合试验 0.157868。
最大绝对应变均为基线 1.026、联合试验 3.853。
联合试验未通过，记录仅作失败诊断。

## 截面射线与滑移试验

[射线筛查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/witness.py)以第 6578 批的身体和外套投影为参考。
在 1280 × 720 的像素中心取样，保留与外部连通的空白区域。
参考开口平面向肘侧平移 40 毫米得到固定端截面。
受检射线在该处位于外层以外。

筛查假设袖筒连续包围手腕，身体与内衬、内衬与外层各留 0.5 毫米。
[固定截面记录](../../build/runs/20261214-133116-room-native-contacts-dacbc8/boundary-witness.json)中有 222 个像素中心进入合计 1 毫米净距区。
[连续边界检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/ray-entries.py)将每条射线与身体、外套投影三角形逐一核对。
最近投影边上的深度按倒数插值。

[深度明细](../../build/runs/20261214-133116-room-native-contacts-dacbc8/ray-entries.json)显示第 89 帧像素中心 (584.5, 489.5) 到皮肤边界为 0.027 像素。
该射线未命中皮肤，最近边深度为 1297.088 毫米。
参考开口平面的射线深度为 1297.527 毫米。
从固定端进入 1 毫米净距区时，深度为 1306.290 毫米。

[受影响时段](../../build/runs/20261214-133116-room-native-contacts-dacbc8/ray-entries.log)为第 73 至 96 帧和第 122 至 170 帧。
按每秒 60 帧计算，共 73 帧，约 1.217 秒。
受检中心至原投影轮廓的最大距离为 0.850 像素，出现在第 130 帧。
该距离只描述覆盖这些样本所需的变化，不代表完整修复的容差。

[滑移试验](../../build/runs/20261214-133116-room-native-contacts-dacbc8/slide.py)沿前臂轴移动内缘和翻折带，过渡环按原始边长分配位移。
射线沿轴向每 0.25 毫米取样，进入净距区的首个区间再二分细化。
第 169 帧的内缘需回缩至少 23.138 毫米。
保持折边轴向跨度时，受检射线要求外圈回缩至少 26.414 毫米。

[滑移轨道](../../build/runs/20261214-133116-room-native-contacts-dacbc8/slide-trial.json)按既有形变权重拟合，峰值为第 175 帧的 28.594 毫米。
第 169 帧身体与外套的联合覆盖改变 124 个像素。
按原始边长复核，平均绝对应变为 0.123103，超出第 6578 批上限。
该试验仅检查滑移的必要条件。

[第 6578 批源轨迹复算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/slide-check.json)显示自交 106250 对次，身体相交 103309 对次。
翻面、穿椅和接缝间隙为零。相对源采样点的最大位移为 28.594 毫米。
复算使用原模型的采样点，候选模型的实机位置误差仍待独立验证。
[专项回归](../../build/runs/20261214-133116-room-native-contacts-dacbc8/final-room-147.log)通过 147 项检查，滑移模型的视觉与应变验收未通过。

房间采用第 6578 批的肩领模型。袖口保留源拓扑与开口。
滑移与绑定试验仅作本地诊断记录。

## 正式房间的肩领复核

调度 6604 和 6609 分别采集正式外套与边接触外套的持杯动作。
调度 6607 使用正式外套的采样点检查另一件外套。
[交叉检查](../../build/runs/20261214-162114-room-c1-merge-54d248/geometry-6607.log)的位置误差为 7.495 毫米，超出 0.01 毫米上限。
每个模型的位置精度以自身实机采样点为准。

调度 6616 核对两组实机轨迹。
动作 8 按每秒 60 帧采样，共 441 帧。
[逐帧结果](../../build/runs/20261214-162114-room-c1-merge-54d248/geometry.json)显示骨骼和形变权重一致。
两组最大位置误差均为 0.00081 毫米。

| 指标 | [正式外套](../../build/runs/20261214-162114-room-c1-merge-54d248/formal-check.json) | [边接触外套](../../build/runs/20261214-162114-room-c1-merge-54d248/live-check.json) |
| --- | ---: | ---: |
| 第 3.90 秒的肩领交线（像素） | [78.80](../../build/runs/20261214-162114-room-c1-merge-54d248/base-own.json) | [12.96](../../build/runs/20261214-162114-room-c1-merge-54d248/merged-own.json) |
| 外套自交对次 | 113062 | 106250 |
| 外套与身体相交对次 | 105032 | 103509 |
| 外套与内衫相交对次 | 155917 | 153995 |
| 平均绝对应变 | 0.120697 | 0.116609 |
| 最大绝对应变 | 1.025978 | 1.025978 |
| 反向法线次数 | 1873 | 1295 |

两组翻面、穿椅和接缝间隙均为零。
肩领交线以 1280 × 720 的主视角计算。
第 6571 批的 41.55 像素对应点面配方。
本表的正式外套取自工程锁 `3ea0419a`。

调度 6626 使用[平滑补光配置](local-light-shadows.md#房间合并配置)与工程锁 `e9676206`。
[候选自身轨迹](../../build/runs/20261214-162114-room-c1-merge-54d248/smooth-check.json)的 441 帧通过相同检查。
[肩领交线](../../build/runs/20261214-162114-room-c1-merge-54d248/smooth-own.json)为 12.96 像素。
[汇总记录](../../build/runs/20261214-162114-room-c1-merge-54d248/review.json)包含资产摘要、逐项回归和光照取样。
