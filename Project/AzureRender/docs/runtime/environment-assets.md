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

## 项目环境图

在 `.azureproject` 的顶层填写可选字段 `renderEnvironment`。示例中的环境图位于项目的 `assets` 挂载目录。

```json
{
  "renderEnvironment": {
    "schemaVersion": 1,
    "asset": "assets:/lighting/studio.azenv"
  }
}
```

Player 按显式启动参数、项目环境图、程序环境的顺序选用全局环境源。显式启动参数为 `--environment <path>`。项目加载时校验挂载引用，即使启动参数提供了另一份环境图。

未知挂载、越界路径、缺失文件和非普通文件均使项目加载失败。全局环境图采用等距柱状投影。图像解码错误由环境资源加载器报告。

材质可将镜面反射源设为 `global-environment` 以采样项目环境图，也可设为 `scene` 以使用场景的反射探针与屏幕空间反射。场景天空模式决定背景画面。

将环境图放入可发布的项目挂载目录。打包器复制挂载内容并重写挂载位置，项目中的挂载引用随描述文件保留。使用 `AzurePlayer --project <file> --check-project` 校验项目引用。

Windows 发布验收使用移动后的包内原生启动器，检查项目环境图、局部探针和启动参数覆盖。运行结果见[项目环境图发布验收](../acceptance/nr/evidence/2026-12-03/project-render-environment-package-l2.json)。

80 刚体中庭联合工程使用项目自有环境图完成定步回放。待机、走路和跑步均沿用关卡的动作配置。角色和相机轨迹与缺省环境回放逐帧一致。输入摘要及混合帧记录见[联合工程环境图验收](../acceptance/nr/evidence/2026-12-04/atrium-environment-animation-l2.json)。
