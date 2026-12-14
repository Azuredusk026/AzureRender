# 衣片接触投影

## 引擎接口

[原生求解器](../../src/animation/cloth/PanelContacts.hpp)接收米制姿态、逆质量、边和接触对。
同一网格可将固定衣片作为活动衣片的支撑面。
不同网格可将内层作为外层的支撑面。
三角形顶点绕序确定朝外方向，支撑顶点的逆质量为零。
调用者持有网格和姿态。每次求解只分配本次迭代的乘子和位置。
结果包含位置、活动约束数和最大残余侵入量。

求解按姿态更新支撑面的有向距离和三角形重心坐标。
扩展位置动力学约束按时间步长的平方缩放柔度。
接触乘子保持非负，边长约束以输入姿态为基准。
迭代交替遍历边的方向，单点修正受位移上限约束。
退化三角形跳过，非法索引与非有限姿态报错。
适用范围为单向点面对接触与离线姿态校正。
任意边边碰撞、双向反馈和两帧之间的扫掠检测仍待实现。

## 内容工具

构建 `AzurePanelContactTool` 和 `AzurePanelContactTests`。
[命令行入口](../../tools/cloth/PanelTool.cpp)使用版本 1 的标准输入流。
首行依次写入版本、点数、边数、接触对数、帧数和步长。
随后写入间隙、接触范围、位移上限、两种柔度及迭代数。
逆质量、边端点、接触对和各帧坐标依次排列。
每个接触对由活动点编号和三个支撑点编号组成。
每帧输出活动约束数、最大残余量和活动点的位移。

[室内工具](../../tools/npr_room/cloth/bake_panels.py)从[配方](../../tools/npr_room/cloth/panels.json)读取网格指纹和衣片种子。
工具沿三角形邻接关系扩展衣片，按绑定位置合并接缝副本。
每帧将接触位移变换回绑定空间，再投影到既有形变轨道。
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
室内渲染线在具备双向边边约束后复验衣层接触与轮廓。

## 参考

约束形式参考 [PositionBasedDynamics 的 XPBD 距离求解](https://github.com/InteractiveComputerGraphics/PositionBasedDynamics/blob/10a70bc146a97873dc3c8fef372f5217e010542e/PositionBasedDynamics/XPBD.cpp)。
该项目采用 [MIT 许可](https://github.com/InteractiveComputerGraphics/PositionBasedDynamics/blob/10a70bc146a97873dc3c8fef372f5217e010542e/LICENSE)。
本模块独立实现单向支撑、活动范围和形变轨道筛选。
