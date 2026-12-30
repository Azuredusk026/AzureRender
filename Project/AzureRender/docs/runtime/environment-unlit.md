# 环境材质的主光着色与裁剪

树冠、远景卡片和装饰表面可以使用环境材质。该材质保留底色纹理的明暗分布，
用主方向光的线性颜色给底色着色。可选顶点色控制局部色彩，自发光独立叠加。

## 材质声明

在 glTF 材质或完整表面文档的 `extras.azureRenderMaterial` 填写下列内容。
画像遵循[材质模式](../../schemas/azure_render_material.schema.json)。

```json
{
  "schemaVersion": 2,
  "class": "environment",
  "environmentUnlit": {
    "schemaVersion": 1,
    "lightMix": 0.7,
    "normalizeLight": 1.0,
    "baseIntensity": 1.0,
    "vertexColor": true
  }
}
```

| 字段 | 范围与默认值 | 含义 |
| --- | --- | --- |
| `lightMix` | 0 至 1，默认 1 | 从白色插值到选定的主光颜色 |
| `normalizeLight` | 0 至 1，默认 1 | 从主光辐亮度插值到其 RGB 单位向量 |
| `baseIntensity` | 0 至 16，默认 1 | 底色的线性倍率 |
| `vertexColor` | 布尔值，默认关闭 | 乘上线性 `COLOR_0.rgb`，缺失时取白色 |
| `ditherFade` | 0 至 1，默认缺省 | 为 `MASK` 材质开启有序裁剪，决定透明度倍率 |

画像顶层还可声明 `displayTransform` 和 `radianceScale`。
[参数覆盖](material-authoring.md)支持 `baseColor`、`doubleSided` 和 `emissiveStrength`，
贴图覆盖支持 `albedo` 与 `emissive`。调整主光响应或裁剪方式时提供完整画像。

底色与自发光分别读取 glTF 纹理绑定的采样器。两者引用同一张图时仍可独立选择过滤和寻址。
缺省时采用材质槽默认值。单级双线性采样设 `minFilter=9729`、`magFilter=9729`。
图像元数据的 `settings.texture` 可以显式覆盖过滤策略，例如 `mipPolicy: "none"` 和 `anisotropy: 1`。

## 着色与覆盖

设 `L` 为本帧表面主方向光的 RGB 辐亮度，`N` 为其单位向量。零辐亮度时两者都取零。
基础颜色和自发光使用 glTF 的线性因子及解码后的颜色纹理。
打开顶点颜色后只将顶点的 RGB 用于底色，透明度沿用底色纹理和因子。

```text
light  = mix(L, N, normalizeLight)
base   = albedo.rgb * vertexTint * baseIntensity * mix(white, light, lightMix)
result = base + emission
```

主视图和平面反射使用相同的主光响应。局部光、法线和镜面反射对该底色无贡献。
主视图继续按项目配置处理辐亮度缩放和显示变换。

`OPAQUE` 保留整个表面。`MASK` 缺省时按 glTF 的 `alphaCutoff` 裁剪。
设置 `ditherFade` 时，以当前附件的像素坐标索引 4 × 4 Bayer 阈值，
用底色透明度乘 `ditherFade` 与该阈值比较。此时 `alphaCutoff` 不参与判断。
单采样下，纯不透明底色的倍率为 0、0.25、0.5、0.75、1 时，每格依次保留 0、4、8、12、16 个像素。
几何多重采样路径按透明度梯度和样本位置处理边界。阴影和反射按各自附件定位格点。
固定镜头下阈值保持稳定，移动时细节可能随采样格点变化。连续透明混合使用其他表面类型。

## 接口与验证

使用 `AssetMaterial` 的 C++ 扩展需要按当前头文件重新编译并使用[视图渲染器](view-renderer.md)的注册版本。
关卡渲染设置的版本为 20。

在 Release 构建中运行 `AzureAssets.TextureMaterialImport` 和 `AzureRender.SceneMaterialFrame` 检查解析与帧参数。
通过项目调度器运行 `tests/python/test_environment_unlit_gpu.py`，
用 `--player` 指定 Player 可执行文件，`--output` 指向空的任务子目录。
附加 `--fixed` 可覆盖固定纹理绑定。用例逐像素检查两帧颜色、裁剪位置和覆盖数量。
