# 环境资源运行时说明

环境资源通过 `loadEnvironmentImage` 读取为 RGBA16F。Radiance HDR 保持浮点动态范围。PNG、JPG 等 LDR 输入先转换到线性空间。OpenEXR 的 R、G、B 通道按线性浮点读取，Alpha 固定为 1。

Character 在支持 RGBA16F 存储图像的设备上，将环境基准层上传后通过 Compute 生成粗糙度预滤波 Mip。漫反射 IBL 采样最粗 Mip，镜面 IBL 按材质粗糙度选择 Mip。环境 Mip 共享同一图像，Compute 按子资源屏障写入各层。设备不支持存储图像时使用 Vulkan 线性 Blit 生成 Mip。

OpenEXR 支持任意数据窗口原点，输出像素按数据窗口从左到右、从上到下排列。缺少通道、空数据窗口、损坏文件或无法打开的文件都会抛出包含文件路径的错误。

发布包包含 OpenEXR、Imath、libdeflate 和 OpenJPH 的运行库及许可证文本。Android 环境资源路径仍由平台适配阶段处理。

资源实现位于 `src/render/EnvironmentAsset.cpp` 与 `src/render/EnvironmentAsset.hpp`。资源测试位于 `tests/EnvironmentAssetTests.cpp`。

## 在编辑器选择工作室环境

从「窗口 → 环境」打开面板。单击顶部的环境名称，按影棚、室内、建筑、自然、天空或对照筛选。
单击球形缩略图即可应用。悬停查看原名、作者和分辨率。
[内置图库](../../assets_public/studiolights/README.md)随引擎安装。图库也收录了旧版晚霞 JPG 和同源 HDR。

- 拖动预览可旋转环境。单击「材质球」或双击预览可切换哑光球与金属球。
- 「照明强度」调节环境光。直接光、局部探针和自发光各自保留设置。
- 「相机背景」可选环境贴图、纯色或程序天空。三种背景都能保留工作室照明。
- 背景模糊为 0 时，视口直接读取原图第 0 层。背景曝光只作用于全景。
- 降低背景不透明度可露出背景颜色。屏幕输出保持不透明。
- 「重置参数」保留选中的环境。「使用场景默认环境」清除图库选择并恢复程序天空背景。

使用「设置 → 场景渲染」调整全局曝光、抗锯齿、渲染管线和阴影柔和度。
选中具备环境组件的节点时，「环境」下方显示对应组件。
在播放和构建期间，面板保持只读。

### 预览与视口

[选择器](../../src/editor/environment/StudioLightPicker.cpp)管理筛选和分页。
环境面板打开时在后台预取球形缩略图。图库使用预生成的透明 PNG，缺图时由对应的全景预览生成。
[预览器](../../src/editor/environment/StudioLightPreview.cpp)在后台读取 1024 × 512 预览图。
零模糊时，480 × 202 的预览按源像素取样。拖动期间复用同一张预览。
预览中的哑光球使用九项球谐照度。金属球按反射方向采样全景。

预览固定观察方向和色调映射。视口使用实际相机、材质和场景后期。
[运行时清单](../../src/runtime/StudioLightLibrary.cpp)解析稳定编号并提供原图路径和漫反射系数。
调整强度、旋转、曝光、模糊和不透明度时复用贴图。
编辑器单独切换全景图时，常规网格和 `mesh.strands` 管线保留几何、材质和毛发缓冲。
编辑器在后台按顺序解码全景。解码期间视口使用已载入的贴图与参数。快速连续选择时只提交最新请求，撤销可取消待提交的切换。
宿主等待在途帧完成，上传新图并生成预过滤层。各帧的环境采样绑定更新后，宿主释放旧图并刷新时域历史。
上传与预过滤阶段会占用主线程。解码或上传失败时保留已载入的贴图与光照参数，错误写入编辑器日志。

清除工作室环境、自定义天空、局部反射探针、变更网格或切换管线时走场景资源加载流程。
扩展默认走同一流程。支持独立切换的渲染器实现 [IStudioLightReceiver](../../src/extensions/IStudioLightReceiver.hpp)。
管线中所有特性均需在 `capabilities()` 返回 `kPerFrameStudioLight`。
扩展在每帧读取当前环境参数，跨帧持有旧贴图的扩展应使用场景资源加载流程。

### 关卡和场景

在 `.azurelevel` 的 `renderSettings` 中写入以下字段。独立 `.azscene` 使用同名的可选记录。
文件保存编号和参数，原图路径由当前安装目录解析。

```json
{
  "skyMode": 1,
  "skyIntensity": 0.49,
  "skyRotation": 35,
  "worldEnvironment": {
    "schemaVersion": 1,
    "studioLight": "photo_studio_loft_hall",
    "backgroundExposure": -1.98,
    "backgroundBlur": 0,
    "backgroundOpacity": 1
  }
}
```

| 字段 | 取值 | 默认值 |
| --- | --- | --- |
| `studioLight` | 取自 `render.environment.list` 的条目编号 | 空字符串 |
| `backgroundExposure` | −8 至 8 EV | 0 |
| `backgroundBlur` | 0 至 1 | 0 |
| `backgroundOpacity` | 0 至 1 | 1 |

通过 `render.settings` 的 `values` 提交同一组字段。
每次提交 `worldEnvironment` 都要带上 `schemaVersion`。
`render.environment.describe` 返回顶层 `properties` 和嵌套 `worldProperties`。
非法字段、错误版本、越界值和未知编号均使整次编辑失败。面板与命令共享撤销和重做记录。

工作室环境使用线性半精度纹理，8K 原图的第 0 层约占 256 MiB。
网格的镜面反射使用粗糙度预滤波。支持存储图像时，末层使用清单中的漫反射系数。
[静态网格毛发](mesh-strands.md)使用同组系数和旋转方向。相机背景参数独立于材质采光。
发布时可按[公共资源筛选规则](game-publishing.md#筛选公共示例)只带用到的条目。

## 场景参数

天空模式、背景色、亮度、朝向和曝光使用 RenderSettings v20 字段。环境面板和编辑自动化通过 `render.settings` 提交字段。用 `render.environment.describe` 查询类型、默认值、范围和单位。

| 字段 | 类型与范围 |
| --- | --- |
| `skyMode` | 整数。0 为程序天空，1 为环境贴图，2 为纯色。 |
| `skyColor` | 三个线性颜色通道，各为 0 至 1。 |
| `skyIntensity` | 0 至 32 的照明倍率。场景未指定工作室环境时，沿用原天空增益。 |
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

场景选择的工作室环境优先作为全局环境源。未选时，Player 依次使用显式启动参数、项目环境图、程序环境。显式启动参数为 `--environment <path>`。项目加载时校验挂载引用，即使启动参数提供了另一份环境图。

未知挂载、越界路径、缺失文件和非普通文件均使项目加载失败。全局环境图采用等距柱状投影。图像解码错误由环境资源加载器报告。

材质可将镜面反射源设为 `global-environment` 以采样项目环境图，也可设为 `scene` 以使用场景的反射探针与屏幕空间反射。场景天空模式决定背景画面。

将环境图放入可发布的项目挂载目录。打包器复制挂载内容并重写挂载位置，项目中的挂载引用随描述文件保留。使用 `AzurePlayer --project <file> --check-project` 校验项目引用。

Windows 发布验收使用移动后的包内原生启动器，检查项目环境图、局部探针和启动参数覆盖。运行结果见[项目环境图发布验收](../acceptance/nr/evidence/2026-12-03/project-render-environment-package-l2.json)。

80 刚体中庭联合工程使用项目自有环境图完成定步回放。待机、走路和跑步均沿用关卡的动作配置。角色和相机轨迹与缺省环境回放逐帧一致。输入摘要及混合帧记录见[联合工程环境图验收](../acceptance/nr/evidence/2026-12-04/atrium-environment-animation-l2.json)。
