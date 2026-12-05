# 材质模板

在项目描述中设定 `"materialStencil": true`，为主颜色绘制启用深度模板附件。附件的模板位在每帧开始清零。启用该配置的项目使用单采样附件执行模板绘制。

在透明材质的二版 `azureRenderMaterial` 中填写 `materialStencil`。字段采用一版格式。渲染器按材质队列稳定排序，队列低于 3000 的绘制先于常规透明组，其余在常规透明组之后。队列范围为 0 至 5000。

| 字段 | 取值 |
| --- | --- |
| `reference` | 模板参考值，0 至 255 |
| `readMask`、`writeMask` | 读取与写入掩码，0 至 255 |
| `compare` | `never`、`less`、`equal`、`less-or-equal`、`greater`、`not-equal`、`greater-or-equal`、`always` |
| `pass`、`fail`、`depthFail` | `keep`、`zero`、`replace`、`increment-clamp`、`decrement-clamp`、`invert`、`increment-wrap`、`decrement-wrap` |
| `depthCompare`、`depthWrite` | `less`、`less-or-equal` 或 `always`，及布尔写入开关 |
| `queue` | 材质提交队列，缺省为 3000 |

镜片可使用零颜色透明度、`always` 比较、`replace` 通过动作和深度写入。后续反射面使用同一参考值的 `equal` 比较，并按自身材质配置加法混合。一个场景可按参考值和掩码隔离多组绘制。

受管包中的通用夹具 `test_material_stencil_gpu.py` 覆盖无写入、两组参考值、读取掩码和前景深度遮挡。

## 房间镜片验收

原镜片按队列 2460 写入模板值 50，原反射面按队列 3100 读取该值。正式播放器在原机位的无镜片对照中变化像素为零。镜片与反射面投影重叠时，变化区域为 13,166 像素，与镜片覆盖区域逐像素一致。两组独立参考值各覆盖 510 像素，前景遮挡和无写入对照的额外像素均为零。

受管包 `20261205-091520-room359-material-stencil-28dcc9` 保存原材质摘要、绑定配置、相机和配对取帧。启用模板的项目使用实际颜色通道。项目缺少模板附件时，渲染器登记清晰诊断并跳过带模板的绘制。
