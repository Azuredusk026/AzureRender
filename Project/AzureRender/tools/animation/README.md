# 骨骼片段压缩校验

[AzureOzzBake](AzureOzzBake.cpp) 在资产构建阶段将一个 glTF 骨骼片段写成 ozz 归档。
工具使用 [ozz-animation 0.17.0](https://github.com/guillaumeblanc/ozz-animation/tree/744eb9d99f606eda849acb0b1204f7a3dc20bca1)。
构建目标为 `AzureOzzBake`。在受管任务目录中指定新文件名。

```text
AzureOzzBake source.glb 0 clip-0.ozz
```

第二项参数是从零开始的片段索引。归档依次保存 `Skeleton` 和 `Animation`。
关节名由源节点索引、斜线与原名组成。骨架按深度优先顺序排列。
每条轨道使用片段内全部骨骼关键时刻的并集，缺少的通道继承绑定姿态。
形变、透明度和事件仍按源工程解释。

## 通过条件

输入包含 1 至 1,024 个平移、旋转和缩放节点。骨骼关键帧须采用线性模式。
工具限制每个片段最多 65,535 个时刻，时刻数与节点数之积至多 4,000,000。
矩阵节点、阶跃或三次样条骨骼轨道需要单独验证转换精度。

工具在每个关键时刻和相邻关键帧间的三个四分点运行
`SamplingJob` 与 `LocalToModelJob`，按节点对照源片段的模型空间矩阵。
各矩阵元素的最大绝对误差须小于或等于 `1e-5`。
超限时工具报告 `maxMatrixError` 并在写入前终止。
这个观测值只覆盖采样点。成功输出的归档供离线复查。

## 播放路径

[曲线与混合适配](../../src/animation/AnimationBlend.cpp)遵照上游
[混合示例](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/samples/blend/sample_blend.cc)及
[局部遮罩示例](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/samples/partial_blend/sample_partial_blend.cc)。
播放器直接解释 glTF 时间和插值模式，使用 ozz 的四元数与矩阵运算。
多个动作和局部遮罩使用 `BlendingJob`。加法层以参考时刻计算局部旋转差。
缩放偏移按源数据的加法语义合成，避免零缩放引发除零。
[回归夹具](../../tests/AnimationCurveTests.cpp)覆盖跨批次混合和小角度旋转。
