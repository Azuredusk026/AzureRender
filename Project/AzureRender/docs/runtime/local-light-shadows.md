# 局部光动态阴影

## 使用范围

聚光灯通过独立光源节点上的 `azure.object-shadow` 组件启用投影。
该节点的 `resourceId` 为空，光源类型为 `spot`。
默认关卡继续使用原有的光源配置。
渲染器按帧筛选有效光源，采用世界空间的位置和方向。
接收对象使用共享网格光照路径。点光源仍采用常规衰减。

组件版本为 1，参数范围见[组件定义](../../src/ecs/ObjectShadow.hpp)。
`atlasPage` 为 8 时自动分配，0 至 7 为显式页号。
`normalBias` 和 `lightBias` 以米为单位。
`filterRadiusX` 和 `filterRadiusY` 指定九点过滤的纹素间距。
聚光灯的外半角须小于 1.5707 弧度。
远平面取灯光半径，近平面为远平面的三十二分之一。
灯具附近的遮挡物应位于近平面之外。

## 投影与资源

[投影构造](../../src/render/local_shadows/SpotShadow.hpp)计算正向深度的透视矩阵。
[场景准备](../../src/scenes/CharacterSceneRenderer.cpp)按稳定标识匹配聚类后的灯。
接收掩码低两位保留表面与角色开关，高位保存从一开始的记录索引。
对象记录布局为第 2 版。透视记录以接收参数的四个分量保存灯光球。
对象阴影与聚光灯共用八个 1024 像素见方的图块。
图集采用 16 位深度，首次使用时分配 16 MiB。
设备须支持对应深度格式、采样资源和图集尺寸。
页号冲突、容量不足与参考对象可见性专用通道冲突均报告错误。

[绘制阶段](../../src/scenes/CharacterShadowFeature.cpp)按帧快照读取实例包围盒。
光源范围内的蒙皮实例参与形变计算及深度绘制。
绘制使用各实例的世界变换和当前姿态。
[采样阶段](../../shaders/object_shadow.glsl)在透视除法后逐点比较深度。
边界采样限制在图块内部。可见性只影响相应聚光灯的入射能量。
图集的同步和销毁沿用场景的对象阴影生命周期。

## 验证

使用 [公开平面夹具](../../tools/npr_room/local_shadows/spot_lab.py)。
运行目录须独立，播放器和资源目录须来自同一构建。

```powershell
python -B -m tools.npr_room.local_shadows.spot_lab $player $resources $output
```

调度 6554 构建播放器。调度 6560 通过[四项原生检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/native-tests.log)。
[关闭投影](../../build/runs/20261214-133116-room-native-contacts-dacbc8/checked-lab/lab-control/frames/frame_000000.png)时，两侧取样亮度均为 131.98。
[右侧遮挡](../../build/runs/20261214-133116-room-native-contacts-dacbc8/checked-lab/lab-right/frames/frame_000000.png)和[左侧遮挡](../../build/runs/20261214-133116-room-native-contacts-dacbc8/checked-lab/lab-left/frames/frame_000000.png)分别使对应区域降到零。
中央亮度均为 152.42。该夹具独立检查三个静态位置配置。
[室内持杯实测](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-verified/held.png)使用 1280 × 720 分辨率。
[动作收据](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-verified/trace-summary.json)覆盖 441 帧。
杯底显隐的同步结果只用于验证道具状态。

## 参考

参考 [Filament 的灯光投影与图集边界](https://github.com/google/filament/blob/e0f90eb519105fa148c750c0f771fce2404043ed/filament/src/ShadowMap.cpp)。
该源码采用 [Apache 2.0 许可](https://github.com/google/filament/blob/e0f90eb519105fa148c750c0f771fce2404043ed/LICENSE)。
本实现采用项目的对象图集、正向深度与帧快照，独立编写投影和采样逻辑。
