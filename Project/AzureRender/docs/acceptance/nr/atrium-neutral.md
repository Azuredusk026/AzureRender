# 中庭交互灯光验收

本机入口为 `FINAL_LAUNCH/Atrium.lnk`。交互项目使用中性布料环境色和前后两组补光。
[实测回执](evidence/2026-12-13/atrium-neutral.json)记录计时、取样区域和文件摘要。
[原创灯光样本](bloom-lab.md)单独记录滤波试验。
[归档与回放核验](atrium-archive.md)列出路线用途、计分表和两部原片的版本。

[固定机位静帧校准](atrium-static.md)记录中庭正面重放图和两组固定相机帧时。

## 交互测量

RTX 4060 Laptop GPU 以 1920 × 1080 回放 780 帧。
计时采用固定步长，每秒 60 帧，第 301 至 780 帧计分。
GPU 取渲染帧时，CPU 取工作时间。
各自将 480 个值从小到大排列，取第 456 个。

| 实测配置 | GPU P95 | CPU P95 |
| --- | ---: | ---: |
| 原交互配置 | 9.95 毫秒 | 5.60 毫秒 |
| 中性布料与正面补光 | 10.18 毫秒 | 6.90 毫秒 |
| 中性布料与前后补光 | 10.29 毫秒 | 6.94 毫秒 |

三组分别运行，差值包含设备负载波动。
交互上限为 GPU 13.81 毫秒、CPU 8 毫秒。
原路线包含 109 个刚体，逐帧核对了 15 条弹簧骨链。
角色、相机、目标、遮挡和关卡重载记录逐帧一致。
不透明物体单通道渲染、视角雾体及时间域屏幕空间反射均启用。

初始挂载试验在零起点第 450 帧按 R 后发生偏离。
其后 330 帧的关卡版本和角色轨迹不符。
该组计时仅作诊断。重载脚本与启动入口均使用 `stage:/playable.azurelevel`。
[项目生成器](../../../tools/native_render/atrium_lighting_variant.py)保留逻辑路径，切换场景挂载目录。

## 背光与材质

[灯光配置](../../../tools/native_render/atrium-neutral.json)控制三份布料的线性环境色。
正面补光强度为 0.56。后侧补光强度为 0.72，镜面系数为 0.08。
两组光源只作用于角色。布料原有的镜面与轮廓响应保持独立。
世界空间光源的相对方向随角色转向变化。

背向相机位于 `(-0.52, 2.25, 5.5)`，目标为 `(0, 2.02, 9)`。
视场角为 35 度。各取同机位第三张 1440p 原始图。
亮度按 8 位显示值的 `0.2126 R + 0.7152 G + 0.0722 B` 计算。
下表为亮度不高于 10 色阶的像素占比。

| 区域 | 原交互配置 | 中性环境色与正面补光 | 前后补光 |
| --- | ---: | ---: | ---: |
| 画面左袖 | 34.7% | 36.5% | 20.8% |
| 画面右袖 | 48.8% | 51.8% | 30.2% |
| 腰背 | 9.1% | 11.2% | 3.1% |

两盏既有角色方向光从正面照入。单独中和环境色会使背面暗部进一步合并。
后侧补光改善了发尾、腰带与袖口的分离度。
右袖内侧仍然偏暗。正面裙摆取样的亮度跨度为 16.28 色阶。
玻璃白带和护栏遮挡仍是近景限制。

## 着色器与部署

本机播放器使用原有的推送常量布局。
以 `01418ed` 的 `shaders/inner_outline.frag` 复编常规与展示两个变体。
原编译件的 SHA-256 均与入口清单吻合。
候选保留布局，仅使用 [25 点滤波](../../../shaders/inner_outline.frag)及其调用。
两个候选编译件均通过 `spirv-val --target-env vulkan1.3` 校验。
显示阈值为 1.05，强度为 0.095。火焰辉光外沿收窄，灯柱全幅差异较小。

在引擎目录指定 `$project` 为已装配中庭项目的根目录。
以下命令生成独立配置。输出路径已存在时保留原件并报错。

```powershell
$env:PYTHONPATH = (Resolve-Path tools).Path
python -B -m unittest native_render.test_atrium_lighting_variant native_render.test_atrium_material_profile native_render.test_atrium_free_camera
python -B -m native_render.atrium_lighting_variant $project
```

运行包位于 `build/runs/20261212-164618-endfield-light-0fa177/`。
`neutral/Launch-Atrium.cmd` 使用原播放器和已登记的着色器。
`project/neutral.azureproject` 挂载独立关卡及三份材质。
其余资产按原路径读取。入口启动检查覆盖 36 帧。
回滚时使用 `neutral/rollback/Atrium.lnk`，原定妆与报告位于 `review/`。

## 本机图像

`FINAL_LAUNCH/demos/` 包含以下检查结果。

| 文件 | 内容 |
| --- | --- |
| `01_endfield_hero_render.png` | 当前 2560 × 1440 定妆图。 |
| `01_endfield_lighting_full.png` | 基线和当前入口的同机位缩略图，左右排列。 |
| `01_endfield_lighting_back.png` | 背向三组对照，按表格顺序从左到右排列。 |
| `01_endfield_lighting_edges.png` | 角色、火焰与灯柱局部，基线在上，当前入口在下。 |
| `01_endfield_final.mp4` | 原交互版本演示，已核对摘要并完整解码 300 帧。 |

成片记录原交互版本的动作和灯光。当前画面以交互入口与定妆图为准。
[历史验收](atrium-render-finish.md)保留极近镜头超限记录及原有雾体误差。

## 技术文章选题

- **中性环境色与定向补光的职责**。通过三组同机位取样区分色偏和背面照度。
- **场景挂载和重载的一致性**。通过 780 帧回放检验启动与重载是否解析到同一关卡。
