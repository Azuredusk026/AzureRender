# 网格辐照度资源

原生场景的覆盖与来源见[中庭验证](../acceptance/nr/irradiance-coverage.md)。
三维资源的上传规则见[体积纹理](volume-image-upload.md)。
场景绑定也支持[三层辐照资源](irradiance-clipmaps.md)。
运行时按版本文件头选择对应加载器和着色程序。

`AZIV0001` 保存通用规则网格的线性方向系数。
`AZIV0002` 保存二阶方向系数。
资源属于 RenderCore 的数据契约。
数据文件自包含，路径由项目资源配置提供。
文件加载后由渲染调用方持有和释放。

## 文件格式

所有整数与浮点数均采用小端编码。
浮点格式为 IEEE 754 单精度。
文件头固定为 36 字节。
每格长度按文件版本解释。
文件大小须精确等于文件头与全部格点的总长。

| 版本 | 每格字节 | 方向表达 |
| --- | ---: | --- |
| `AZIV0001` | 64 | 线性三项与常量 |
| `AZIV0002` | 128 | 二阶九项 |

| 偏移 | 内容 |
| --- | --- |
| 0 | 八字节版本标识 `AZIV0001` 或 `AZIV0002` |
| 8 | 网格原点，三个浮点数 |
| 20 | 等距采样间隔，一个正浮点数 |
| 24 | 网格尺寸，三个正的 32 位无符号整数 |
| 36 | 依次排列的网格采样 |

采样按 `x+nx*(y+ny*z)` 排列。
线性格点包含红、绿、蓝三组四维浮点系数。
每组顺序为世界空间 `X、Y、Z、常量`。
其后保存有效权重，以及三个零值保留字段。

二阶格点按红、绿、蓝依次保存八个系数。
顺序为 `X、Y、Z、常量、XY、YZ、Z²、XZ`。
随后保存三色的 `X²−Y²` 系数及有效权重。
末尾四个浮点位置为零值保留字段。

系数与坐标须全部有限。
有效权重范围为 `[0,1]`。
尺寸乘积上限为 `1,048,576`。
加载器拒绝未知版本、错误长度和非零保留字段。

## 查询与求值

入口为 [IrradianceVolume.hpp](../../src/render/IrradianceVolume.hpp)。
`load(path)` 加载文件，`decode(bytes)` 加载内存。
`encode()` 可生成对应文件字节。
直接构造网格后须调用 `validate()`。

`query(worldPosition)` 对八个相邻格点做三线性插值。
各格系数先乘有效权重，再累加。
查询结果的 `weight` 是相同权重的插值结果。
范围外查询返回零系数与零权重。

`sample.evaluate(unitWorldNormal)` 评价方向系数。
每色结果为线性方向项、常量及二阶项之和。
最终颜色按零值下限钳位。
插值发生在系数阶段，钳位发生在最终求值阶段。
单位法线以外的输入会被拒绝。

`IrradianceBasis` 声明网格的方向表达。
二阶附加项使用独立格点数组 `quadraticCells`。
数组长度与网格格点数量一致。
格式、存储归属和非有限系数均参与校验。

查询所得系数已经包含有效权重。
调用方直接使用求值结果作为体积贡献。
剩余环境贡献乘以 `1-sample.weight`。
缺失格点的有效权重为零。

## 场景绑定与 GPU 消费

场景图形入口按文件头消费两种网格格式。
公共上传入口为 `packIrradianceGridCells`。
共享求值程序位于 `irradiance_grid.glsl`。
二阶房间画面按[房间环境光](../acceptance/npr-room/windows-atmosphere.md#原版环境光探针)继续验收。

关卡通过 `irradianceVolume` 绑定资源。
单资源绑定支持版本 1 至 3，按可见节点切换网格时使用版本 4。默认强度为 1，默认关闭。
强度须为有限非负数，启用时须提供资源。
采样规则见[辐照接收位置](irradiance-query.md)。

```json
{
  "irradianceVolume": {
    "version": 2,
    "asset": "assets:/field.aziv",
    "intensity": 1,
    "enabled": true
  }
}
```

资源引用参与依赖扫描、打包与内容指纹。
项目迁移通过资源数据库解析相对引用。
场景文档保存同一绑定契约。

## 按节点选择网格

版本 4 通过 `variants` 指定一组规则网格。每项包含一个可渲染节点标识和一份 `AZIV0001` 或 `AZIV0002` 资源。
节点标识在列表内唯一。关卡加载时校验节点和资源，强度及采样规则由整组共用。

室内工程的复验配置如下。两份网格随工程资源装配，天气控制器在同一帧更新天空节点的可见性与灯组。

```json
{
  "irradianceVolume": {
    "version": 4,
    "enabled": true,
    "intensity": 1,
    "variants": [
      {"activationNode": "source-weather-night", "asset": "assets:/source-atmosphere/night.aziv"},
      {"activationNode": "source-weather-cloudy", "asset": "assets:/source-atmosphere/cloudy.aziv"}
    ]
  }
}
```

渲染器按当前帧场景快照选择唯一可见的节点。关闭绑定、所有节点隐藏或多个节点同时可见时，环境贴图提供漫反射。
示例中白天与日落使用环境贴图。夜间与多云各自选中一份网格，有效权重为 1 的格点完全替换对应的环境漫反射。
镜面环境反射和局部灯光分别计算。切换时可在渲染日志的 `Irradiance selection` 中查看节点标识或 `environment`。

场景加载时预先打包各网格。每个在途帧槽独占一个按最大网格分配的缓冲区。
帧槽回收后，仅当所选网格与该槽驻留内容不同时才上传数据。选择变化会使时域历史失效。

### 室内探针的颜色与强度

源工程以线性空间记录 `RenderSettings.ambientProbe.Evaluate` 的 26 个方向。
输入是供漫反射使用的方向响应。网格按原值拟合，坐标转换翻转 Z 轴。源端生成探针时的烘焙步骤由源工程负责。
两份网格对源端求值的最大绝对误差为 6.44 × 10⁻⁸。额外施加一次归一化余弦卷积后，多云误差达到 0.8084。
额外乘 π、除以 π 或施加伽马编码时，多云误差分别为 5.5675、1.7722 和 1.0838。

通用表面的基础颜色纹理默认由 sRGB 格式解码，线性漫反射颜色乘以环境遮蔽和网格响应。
这一乘法与 [Unity URP 的环境漫反射计算](https://github.com/Unity-Technologies/Graphics/blob/2022.3/staging/Packages/com.unity.render-pipelines.universal/ShaderLibrary/BRDF.hlsl#L147-L151)一致。
[lilToon 的光照函数](https://github.com/lilxyzw/lilToon/blob/master/Assets/lilToon/Shader/Includes/lil_common_functions.hlsl#L867-L955)还会按光照方向构造亮部和暗部响应。源场景角色的具体着色分支需要单独核验。

[室内与公开夹具实测](../acceptance/npr-room/evidence/2026-12-05/irradiance-variants-l2.json)使用源强度 1 复验正式入口。两种天气各有九帧选中网格，排除界面时钟后，与静态绑定逐位一致。首帧天空节点尚未激活，画面与环境光对照一致。
多云纸面八位亮度均值为 238.95，未绑定时为 195.50。八个取样区内各通道均低于 254，但多云画面偏亮。强度 0.25 仅用于诊断，缺少源曝光与归一化依据。
房间接入时应保留原强度对照，先核对材质对方向光和环境光的合成，再决定发布配置。

## 网格上传与采样

渲染器持有加载后的 CPU 网格与 GPU 缓冲。
线性格点按四组 `vec4` 上传，步长为 64 字节。
二阶格点按八组 `vec4` 上传，步长为 128 字节。
上传字节与对应版本文件的格点载荷一致。
存储缓冲绑定为 24，两种纹理路径共用。
三个相机参数保存原点、间距、尺寸和强度。
查询标志的位三表示二阶系数布局。
网格关闭时，完整查询标志为零。

片元按世界位置插值系数与有效权重。
着色法线参与方向求值，最终结果乘配置强度。
漫反射环境项乘剩余权重后与网格贡献相加。
网格贡献同时使用材质漫反射颜色和环境遮蔽。

存储范围须满足设备的缓冲大小上限。
资源替换触发场景重载，强度与启用支持快照更新。
场景卸载释放网格与缓冲。
缺省场景使用零值占位缓冲。

## 验证与使用范围

CPU 夹具使用独立的彩色方向场。
夹具覆盖边界、缺失格点及插值后钳位。
文件测试覆盖版本、尺寸、有限值和保留字段。
原生数据导出是该公共契约的另一种使用方式。

`AzureRender.IrradianceGridGpuData` 核对上传布局与加载分派。
`AzureRender.IrradianceGridGpu` 使用生产求值程序。
通用夹具覆盖两种格式、有效权重、边界及最终钳位。
原版方向的双设备证据见[环境光探针](../acceptance/npr-room/windows-atmosphere.md#原版环境光探针)。

GPU 夹具入口为 `python -m native_render.irradiance_lab`。
运行目录位于 `build/runs/20261017-175206-nr-playable-integration-d4e789/`。
`irradiance-lab-relocation/` 保存六组像素对照。
最大线性颜色误差为 0.00520，阈值为 0.012。

用例覆盖开关、方向场、强度、空洞和范围外。
固定纹理路径同时覆盖项目目录迁移。
验证层与资源释放检查全部通过。
`probe-lab-gi-regression/` 的八组反射回归通过。

此格式表达已采样的候选方向场。
数据生产者负责源坐标、系数语义和激活规则。
原生场景的区域覆盖及层级过渡另有消费契约。

## 双方向环境光转换

`tools/cli/assets/build_directional_ambient.py` 从二阶网格生成线性网格。
该工具适用于用两个方向近似环境光的卡通材质对照。
输入的世界方向指向主光，颜色为已乘强度的线性 RGB。
可选亮度上限作用于环境亮端与主光颜色之和。
`--bright-to-white` 在上限处理后将亮端向白色插值，接受零至一的比例。
设置正比例时，先将合成亮端的负通道钳制为零，再插值并扣除主光。
暗端继续使用反方向的环境光样本。
转换保留网格位置、间距、尺寸及各样本的有效权重。
同一关卡中，引用该网格的接收材质都会受到影响。

```powershell
python -B tools/cli/assets/build_directional_ambient.py --input source.aziv --output paired.aziv --to-light 0 1 0 --light-rgb 0.2 0.25 0.2 --light-ceiling 1
```

输出使用新路径，原网格可直接用于回退。
[头发同帧对照](../acceptance/nr/evidence/2026-11-25/room-hair-surface/README.md)列出两种天气的适用范围。

## 均匀辐照的局部作用范围

`tools/cli/assets/localize_irradiance_grid.py` 从空间上均匀的线性或二阶网格生成局部体积。
`--lower` 与 `--upper` 是完整接收辐照的世界坐标范围，`--spacing` 为采样间距。
工具把范围向外对齐到格点，并在六个方向各增加一层权重为零的边界。
内部样本保留源系数与权重。边界层通过已有的三线性插值过渡到场景照明。
输出体积须位于源网格内。以下命令将结果写入新文件。

```text
python -B tools/cli/assets/localize_irradiance_grid.py input.aziv local.aziv --lower 0 0 0 --upper 1 1 1 --spacing 0.1
```
