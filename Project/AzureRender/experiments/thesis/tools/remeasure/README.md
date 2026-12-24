# 双设备球体复测

本工具服务于论文的离屏三路径实验。
采集器按设备冻结程序摘要和计划，离线分析器按区组验收。
同一套校验覆盖手机和笔记本。正式计时、验证层和抓帧分别执行。
课程原稿、原始数据和答辩材料按[材料说明](../../docs/materials.md)在本地管理。

## 设备与范围

| 配置 | 资格与用途 |
| --- | --- |
| 小米 14 系统驱动 | 先前的原厂资格探测报告 Vulkan 1.3.128，申请本地读取扩展返回 −7。此配置没有三路径计时。 |
| 小米 14，Adreno 750 | 测试进程加载 [Mesa Turnip 26.0.0 R8](https://github.com/K11MCH1/AdrenoToolsDrivers/releases/tag/v26.0.0-rc08)，报告 Vulkan 1.4.335。 |
| GeForce RTX 4060 Laptop GPU | NVIDIA 595.79，Vulkan 1.4.329，另做同步验证及 RenderDoc 1.46 复验。 |

第三方驱动包注明含非官方补丁。[打包脚本](android/generate.py)核对指定发行包的 SHA-256。
[应用入口](android/entry.cpp)根据 Android 的硬件模块接口在进程内取函数地址。
[兼容层](android/compat.c)只覆盖离屏所需符号。
该路径未验收交换链、原生栅栏合并或其他手机型号。

[清单](android/AndroidManifest.xml)不申请应用权限。
应用用调试模式支持私有目录读写，测试结束后卸载。
[构建入口](android/build.ps1)设置 16 KB 原生库对齐和 APK 对齐。
本地签名文件、APK 和第三方驱动本体均不随结果交付。

## 实验协议

[球体采集器](sphere.py)使用工具目录中的资格判断和帧统计。
手机和笔记本共用源程序、九份 SPIR-V 和种子 20261112。
每台设备分别完成 12 次预试，每次预热 30 帧、记录 60 帧。
同一设备和负载的三条路径须给出相同的图像摘要。

正式计划覆盖 1080p 和 1440p，网格分别含 960 和 16,128 个三角形。
每种负载从六种顺序中无放回抽取五种。每个区组启动三个独立进程。
每次预热 300 帧、保留 1,000 帧。先测笔记本，再测手机。
区组号代表总计划位置。各设备沿本机子序列执行。

手机使用 USB 供电。前后检查电量至少 20%、电池温度低于 39 °C、系统热状态为零。
启动前须低于 37.5 °C。运行中每隔约四秒再次检查。
笔记本要求交流电供电、GPU 低于 86 °C 且两种热降频标记均未激活。
边界记录仅覆盖读取传感器的时刻。

原生程序保留固定的 `pilot-environment-not-qualified` 字段。
[验收程序](results.py)另行检查计划、进程、前后状态、路径计数、帧数和图像摘要。
分析只采用 `accepted.json` 所指向的完整尝试。
手机总计划第 24 组首轮遇到调度时限，保留中断记录并整组重跑。

[同步验证](validate.py)对桌面十二个配置逐项启用验证层。
首次诊断发现缺少可选叠加层清单，加载器另报七条过滤提示。
复测的进程单独指定空隐式层目录和显式验证层路径。
同一可执行文件在十二项复测中均无错误或警告。
[抓帧复验](sphere_trace.py)检查三次绘制、子通道切换、动态映射和三处屏障。

## 离线复算

从本地证据包解压到受管目录，令环境变量 `THESIS_DATA` 指向解压目录。
在论文实验根目录使用 Python 3.11，依赖见[依赖清单](../../requirements.txt)。
以下操作只读取已有数据，缺少汇总时前两条命令会创建汇总。

```powershell
python -B tools/remeasure/results.py "$env:THESIS_DATA/spheres"
python -B tools/remeasure/sensitivity.py "$env:THESIS_DATA/spheres"
python -B tools/remeasure/audit_spheres.py "$env:THESIS_DATA/spheres"
```

[数值复核](audit_spheres.py)独立计算平均秩和线性插值 P95。
对 24 项配对比较逐一枚举 1,048,576 种符号分配和 4,096 种合规排程。
两项笔记本 P95 比较存在并列绝对差。零差和组内并列须另行评估。
[敏感性分析](sensitivity.py)逐负载置换设备标签，另算首尾各 200 帧的配对变化。

每台设备均有 20 个区组。三条路径在各自设备内的图像一致。
两机在 1440p 高精度网格有一个像素不同。
20 组 DRLR 相对子通道的 GPU 时间变化中位数分别为 +7.90% 和 +1.61%。
仅限实测的设备和驱动组合。附件流量按格式和读写次数建模。

## 构建与验收记录

2026 年 12 月 25 日使用 Windows Release 基准和 Android ARM64 离屏程序。
桌面基准通过 `Thesis.Workload` 和 `Thesis.Contracts`。
使用锁定的 Fox 与 FlightHelmet 输入后，Python 测试共 35 项，均通过。
[回归测试](../../tests/test_remeasure.py)覆盖排程、边界拒绝、并列秩和分层枚举。
