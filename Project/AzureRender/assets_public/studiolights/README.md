# 工作室环境库

`world/catalog.json` 是编辑器和 Player 共用的清单。场景保存稳定的 `studioLight` 编号。全景原图放在 `world/`，球形缩略图使用 80 × 80 透明 PNG，实时材质球和面板预览使用 `world/previews/` 中的 1024 × 512 半精度 EXR。文件随引擎安装，可离线使用。

| 类别 | 条目 | 用途 |
| --- | --- | --- |
| 影棚 | 柔光棚、日光棚、老影室 | 观察反光轮廓、漫反射层次和侧窗逆光 |
| 室内 | 松木阁楼、木屋客厅、暖灯客厅 | 比较木材反射、混合色温和暗部 |
| 建筑 | 拱顶展厅、暮色庭院、海港日落 | 观察大空间遮挡、暖色光源和低角度日光 |
| 自然 | 林间日光、苔石溪谷、秋日林道 | 检查高频反射、树荫和林间光斑 |
| 天空 | 柔白天光、层云天光、蓝调薄暮、晴空晨曦、晚霞原光 | 检查晴天、阴天和暮色下的色彩 |
| 对照 | 旧版晚霞 | 复查历史场景使用的色调映射 JPG |

## 来源与分辨率

清单为每个条目记录原名、作者、来源页、许可、宽度、编码字节数和原图、预览、缩略图的 SHA-256。16 个环境取自 [Poly Haven](https://polyhaven.com/license)，按线性 RGB 半精度 EXR 保存。

老影室使用 8K 源图。其余影棚、室内、建筑和自然环境均为 4K，天空为 2K。预览与相机背景采用各自的纹理。

[ambientCG Evening Sky HDRI 007B](https://ambientcg.com/view?id=EveningSkyHDRI007B) 包含 2K HDR 原图和色调映射后的 JPG。两份文件保留发布时的原始字节。历史图的 SHA-256 为 `7a50dfb01ff8e12b4b3dfbcbae4ef698ee46f05ee468a691d80c11446bf3aeba`，与角色渲染验收记录一致。HDR 编号为 `evening_007b`，JPG 编号为 `evening_007b_ldr`。

## 增加环境

1. 把具备分发许可的半精度 RGB 或 RGBA EXR 放到 `world/`。使用 2∶1 等距柱状投影，宽度为 1024 至 8192 像素，源文件最多 64 MiB。
2. 在清单 `worlds` 数组中填写唯一的 `id`、分类 `group`、中英文短名 `title` 和 `english`、原名 `name`、作者 `author`、来源 `url`、许可 `license` 和文件名 `image`。编号使用小写英文字母、数字、连字符和下划线。现有分类为 `studio`、`interior`、`architecture`、`nature`、`sky` 和 `reference`。
3. 在引擎根目录执行 `python -B tools/cli/assets/studio_lights.py --refresh <id>`。离线工具使用 NumPy、OpenCV 和 OpenEXR 3 的 Python 绑定，生成预览、每像素取样 16 次的球形缩略图和九组 RGB 漫反射系数，并补齐文件信息。
4. 执行 `python -B tools/cli/assets/studio_lights.py` 核对全部文件。只读核对仅依赖 Python 标准库。重启编辑器后可从环境窗口选用新条目。
