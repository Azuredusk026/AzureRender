# 骨骼片段归档

[AzureOzzBake](AzureOzzBake.cpp)将 glTF 骨骼数据写入离线归档。
构建目标为 `AzureOzzBake`，使用 [ozz-animation 0.17.0](https://github.com/guillaumeblanc/ozz-animation/tree/744eb9d99f606eda849acb0b1204f7a3dc20bca1)。
在受管任务目录中为每份输出指定新文件名。

## 导出与复核

| 用途 | 命令 |
| --- | --- |
| 导出骨骼片段 | `AzureOzzBake source.glb 0 clip-0.ozztracks` |
| 复核轨道归档 | `AzureOzzBake --verify-tracks source.glb 0 clip-0.ozztracks` |
| 导出兼容格式 `Animation` | `AzureOzzBake source.glb 0 clip-0.ozz` |
| 导出骨架 | `AzureOzzBake source.glb --skeleton-only rig.ozz` |
| 对照已打包的骨架 | `AzureOzzBake --verify-skeleton source.glb prepared.glb` |

正式片段归档使用高精度 `.ozztracks`。导出器先重读归档并校验模型空间误差，再写入目标路径。
`--tracks` 可以显式选择同一导出格式。需要原生 `Animation` 的调用方以 `.ozz` 指定兼容格式。
片段索引从零开始。骨架以深度优先顺序排列。
关节名由源节点索引、斜线与节点原名组成。
缺少骨骼通道时，导出器取绑定姿态。
形变、透明度及事件数据由源工程提供。

## 轨道归档格式

`.ozztracks` 使用 ozz 的 `OArchive` 和 `IArchive`。
归档首项为标记 `azure-ozz-tracks`、版本 1 的头部。
头部依次包含无符号 32 位片段索引和单精度秒数。
头部之后是一个原生 `Skeleton`。

每个关节依次保存位移 `Float3Track`、旋转 `QuaternionTrack` 和缩放 `Float3Track`。
读取顺序与骨架关节顺序一致。轨道数量为关节数的三倍。
采样比例为片段时间除以时长。
局部姿态经 `LocalToModelJob` 得到模型空间矩阵。

轨道导出器先在内存中重读归档，再执行矩阵校验。
复核命令用同一源资产和工具构建重建归档，逐字节检查外部文件。
旧式片段归档依次保存 `Skeleton` 和 `Animation`。
骨架归档只保存 `Skeleton`。
播放器从 glTF 读取局部姿态并使用现役骨架求值入口。

## 精度与预算

骨骼输入须为平移、旋转和缩放节点，骨骼关键帧采用线性模式。
节点数上限为 1,024，源时刻数上限为 65,535。
源时刻数与关节数的乘积上限为 4,000,000。

轨道导出依次尝试每个源间隔 1、4、16、32、64 等分。
动态旋转保留采样键。平移、缩放与恒定旋转使用原生轨道优化器。
优化容差为 `1e-6`，发布判定使用完整模型空间矩阵。
每次尝试最多生成 1,000,000 个关节时刻，归档上限为 64 MiB。

轨道校验覆盖原始关键时刻和 211 个额外离网格时刻。
每个源间隔至少划分 16 段，每个导出间隔至少划分 4 段。
校验时刻数与关节数的乘积上限为 4,000,000。
旧式片段校验覆盖关键时刻与区间三个四分点。
两种格式均要求每个矩阵元素的最大绝对误差不超过 `1e-5`。
输出记录首个符合门槛的候选体积、等分数和最坏误差位置。
超限或耗尽预算时，导出器在写入文件前终止。
验收结论覆盖所测时刻。

原生 `Animation` 使用半精度位移、缩放和量化旋转。
单位旋转夹具的模型矩阵误差为约 `4.317e-5`。
同一夹具以单精度轨道归档时，所测矩阵元素误差为零。

## 复跑

从引擎根目录运行回归工具，将结果写入新的受管任务子目录。

```text
python -B tools/animation/test_ozz_bake.py --executable build/ninja-msvc-release/AzureOzzBake.exe --output build/runs/<任务目录>/tests
```

回归覆盖三套项目角色的 24 个片段，以及通过、超限和插值边界夹具。
结果包含输入摘要、工具摘要、归档字节数和矩阵误差。
[发行版验收报告](../../build/runs/20261213-232757-ozz-native-track-export-8420f3/track-export-validation.md)
记录逐片段复核及旧式归档的字节兼容性。
