# 重复底色纹理烘焙

`tools/cli/assets/bake_albedo_detail.py` 将静态重复图层合成到模型使用的底色图。
输出采用底图分辨率，适用于两层共享 UV 且混合强度固定的表面。

```powershell
python tools/cli/assets/bake_albedo_detail.py --base base.png --detail grain.png --repeat 4 2 --opacity 0.25 --output mixed.png
```

`--repeat` 指定横向和纵向的正整数重复次数。`--opacity` 的范围为零至一。
工具将输入颜色从 sRGB 转为线性值，以细节透明度和指定强度混合颜色，
再编码为 sRGB。缩小按像素面积取平均，放大按相邻像素做周期性线性插值。
底图的透明度继续生效。输出路径须为新文件。

[墙面验收](../acceptance/nr/evidence/2026-11-25/room-wall-decals/README.md)记录原纹理、表面距离和两个机位的回放结果。
