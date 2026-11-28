# 环境资源运行时说明

环境资源通过 `loadEnvironmentImage` 读取为 RGBA16F。Radiance HDR 保持浮点动态范围。PNG、JPG 等 LDR 输入先转换到线性空间。OpenEXR 的 R、G、B 通道按线性浮点读取，Alpha 固定为 1。

Character 在支持 RGBA16F 存储图像的设备上，将环境基准层上传后通过 Compute 生成粗糙度预滤波 Mip。漫反射 IBL 采样最粗 Mip，镜面 IBL 按材质粗糙度选择 Mip。环境 Mip 共享同一图像，Compute 按子资源屏障写入各层。设备不支持存储图像时使用 Vulkan 线性 Blit 生成 Mip。

OpenEXR 支持任意数据窗口原点，输出像素按数据窗口从左到右、从上到下排列。缺少通道、空数据窗口、损坏文件或无法打开的文件都会抛出包含文件路径的错误。

发布包包含 OpenEXR、Imath、libdeflate 和 OpenJPH 的运行库及许可证文本。Android 环境资源路径仍由平台适配阶段处理。

资源实现位于 `src/render/EnvironmentAsset.cpp` 与 `src/render/EnvironmentAsset.hpp`。资源测试位于 `tests/EnvironmentAssetTests.cpp`。

## 场景参数

天空模式、背景色、亮度、朝向和曝光使用 RenderSettings v20 字段。环境面板和编辑自动化通过 `render.settings` 提交字段。用 `render.environment.describe` 查询类型、默认值、范围和单位。

| 字段 | 类型与范围 |
| --- | --- |
| `skyMode` | 整数。0 为程序天空，1 为环境贴图，2 为纯色。 |
| `skyColor` | 三个线性颜色通道，各为 0 至 1。 |
| `skyIntensity` | 亮度倍率，0 至 32。 |
| `skyRotation` | 角度，−360 至 360 度。 |
| `exposure` | 曝光值，−8 至 8 EV。 |

编辑请求省略的字段保留当前值。非法字段值拒绝整次编辑。场景和关卡从已保存的字段恢复参数，旧版本按文档迁移规则确定缺省值。
