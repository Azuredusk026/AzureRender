# 小熊猫网格制作

[ember.blend](ember.blend) 用 Blender 5.1.2 制作。模型、毛色和景片均由本工程生成。打开文件后可在顶点绘制模式修改毛色，或在编辑模式调整网格顶点。集合 `stage` 与 `swatch` 在制作视图内默认隐藏，可在大纲视图中单独打开。

## 从制作文件导出

在本目录运行以下命令。将 Blender 可执行文件放入搜索路径。导出会替换同名的八个 GLB。

```powershell
blender -b ember.blend --python-exit-code 1 --python panda.py -- --export
python -B manifest.py --write
python -B manifest.py
```

[资源清单](assets.json)记录输入文件、导出器版本、网格统计与 SHA-256。纯检查使用最后一条命令。脚本校验前将 CRLF 归一为 LF。

[panda.py](panda.py) 定义原始形体、花纹、各部件局部原点和展示台。[grove.py](grove.py) 生成暮林远景。[export_mesh.py](export_mesh.py) 写入三角形、材质与嵌入纹理。

需要从形体配方重新制作时，先备份手工修改的文件，再执行 `blender -b --factory-startup --python-exit-code 1 --python panda.py`。这条命令会重建制作文件和全部网格。

## 属性和坐标

| Blender 点域属性 | glTF 属性 | 用途 |
| --- | --- | --- |
| `Coat` | `COLOR_0.rgb` | 线性固有色。取值范围为 0 至 1 |
| `Length` | `COLOR_0.a` | 相对长度。三个角均为 0 的面不分配毛根 |
| `Comb` | `TEXCOORD_1` | 局部生长方向。转为 Y 向上后按八面体编码到单位方形 |
| `Chart` | `TEXCOORD_0` | 基底纹理坐标 |

头、身体、尾巴分开导出。眼睛和口鼻作为独立网格，按头部原点挂接。眼球文件左右复用。闭眼弧线位于 `lids` 集合，制作时默认隐藏。

制作时保持对象自定义属性 `part`、`pivot`、`columns` 与点序一致。改变拓扑后需重建颜色表格及梳向。各部件使用静态三角形，整体运动交给节点变换。

带颜色的环状曲面按行绘制。导出器仅在纹理接缝处复制顶点，保留原始法线与梳向。清单工具核对顶点数，并检查每个三角形覆盖的横向纹理区间，以免虹膜或背部跨越整张颜色图。

通用采样器支持普通三角网格。关闭 `groomMap` 后由几何法线提供生长方向，颜色使用组件的 `tint`。导出的 `swatch.glb` 是独立的绒面样件。
