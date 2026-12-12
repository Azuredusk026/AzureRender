# 中庭角色与渲染验收

本机启动入口为 `FINAL_LAUNCH/Atrium.lnk`。运行包包含独立复制的播放器与着色器，并按清单校验输入文件。
`FINAL_LAUNCH/demos/01_endfield_final_report.md` 提供定妆、成片、背光及贴栏对照。候选待终审。

## 受光与雾体

[角色展示配置](../../../tools/endfield_native/atrium-showcase-profile.json) 记录补光、五个布料槽的阴影漫反射和定妆机位。
[固定背向试验](evidence/2026-12-12/atrium-render-finish.json) 记录布料取样与定向回归。

[自由镜头校准工具](../../../tools/native_render/atrium_free_camera.py) 读取中庭关卡与 `captured-fog/captured-view.azfog`。
捕获体积对应源机位。自由镜头使用第 3 版雾绑定，按视角生成 64 × 36 × 96 的近场雾体，并叠加解析空气散射。
51 个深度层用于拟合均匀介质，另取 63 层验证。透射率平均绝对误差为 0.00040。局部密度和远场散射仍属近似。
玻璃使用原有折射和探针。反射物移出屏幕时，边缘细节会减弱。

在引擎目录运行以下命令。输入为已装配灯光和布料的 109 刚体工程副本，输出为新的关卡文件。
交互模式将跟随点设为 1.85 米，镜距设为 5.35 米。演示模式沿用输入工程的近身镜头。

```powershell
python -B tools/native_render/atrium_free_camera.py $project $interactiveLevel
python -B tools/native_render/atrium_free_camera.py $project $showcaseLevel --showcase
```

## 实机验收

[演示路线](../../../tools/endfield_native/atrium-showcase-route.json) 包含待机、走路、跑步、转身和急停。
15 条弹簧骨链运行，最短镜距为 2.98 米。成片为 1080p、每秒 30 帧，共 300 帧，全帧解码通过。
[结构化结果](evidence/2026-12-12/atrium-free-camera.json) 中的 A、B 分别表示解析雾基线与逐视角生成雾体的同机位取样。
取样框按左、上、右、下排列，右侧与下侧边界均为开区间。近黑阈值为显示亮度 10 色阶。

RTX 4060 Laptop GPU 以 1080p、60 Hz 执行 780 帧输入回放。第 301 至 780 帧计分。角色轨迹和重载帧一致。

| 机位 | 最短镜距 | GPU P95 | CPU P95 |
| --- | ---: | ---: | ---: |
| 交互基线 | 5.32 米 | 9.94 毫秒 | 6.02 毫秒 |
| 原贴栏镜头首次测量 | 0.14 米 | 18.65 毫秒 | 7.03 毫秒 |
| 原贴栏镜头复测 | 0.14 米 | 15.72 毫秒 | 7.27 毫秒 |

原贴栏镜头首次测量超过 GPU 16.6 毫秒预算，复测满足 GPU 16.6 毫秒和 CPU 8 毫秒预算。
交互入口避开衣领，前景护栏仍会压暗衣服并遮挡部分下肢。

## 布料、辉光与玻璃

[材质配置](../../../tools/native_render/atrium-material-profile.json) 由[独立生成工具](../../../tools/native_render/atrium_material_profile.py)读取。
命令 `python -B tools/native_render/atrium_material_profile.py $project $output` 将关卡、五份布料材质和五份玻璃模型输出到新的独立目录。
应用时按输出文件的相对路径装配到运行包副本。校验覆盖接收组、材质名称、网格数量与容器版本。工具保留玻璃模型的二进制块，测试入口为[材质生成回归](../../../tools/native_render/test_atrium_material_profile.py)。

### 根因与取舍

- 黑布的阴影漫反射影响大面积底色，镜面输入和随角色移动的轮廓灯决定局部亮边。五份布料分别配置 `shadowScale` 与 `specularInput.scale`，两盏材质轮廓灯强度为 1.12。主光、曝光及调色表保持场景设定。右袖暗部取样的近黑比例由 19.35% 增至 20.36%。实现见[材质参数上传](../../../src/assets/MaterialSurfaceProfile.hpp)及[角色受光](../../../shaders/mesh.frag)。
- 玻璃折射以纹理值偏移场景采样坐标。深度跨越前景时，着色器依次尝试完整偏移、四分之一偏移和原坐标。偏移幅度会放大亮线的不连续。五处玻璃使用 0.0046 的折射强度，保留原纹理，透射背景亮度系数为 0.304。实现见[折射坐标选择](../../../shaders/surface_response.glsl)及[材质加载](../../../src/assets/GltfLoader.cpp)。
- [辉光合成](../../../shaders/inner_outline.frag)对八个邻域采样分别扣除阈值，再按强度混合。阈值为 0.8，强度为 0.118，允许较暗发光边沿参与混合，同时限制高亮外溢。采样半径保持原值，火焰和灯柱的视觉变化较小。

### 量测与对照

当前交互入口和上表的交互基线使用相同的 780 帧摄像机及角色轨迹。GPU P95 为 9.95 毫秒，CPU P95 为 5.60 毫秒，分别满足 13.81 和 8 毫秒的预算。
[材质实测记录](evidence/2026-12-12/atrium-material-review.json) 保留成片、图像摘要、采样范围和基线压力记录入口。上表的极近镜头数据来自雾体与镜头校准阶段。

本机对照图位于 `D:/Projects/FYP-coordination/FINAL_LAUNCH/demos/`。A 表示交互基线，B 表示本轮候选。

| 文件 | 证据 |
| --- | --- |
| `01_endfield_finish_comparison.png` | 相同定妆机位和姿态，左右对照面部、玻璃、反射与内衬。 |
| `01_endfield_cloth_comparison.png` | 同一路线第 6.9 秒的外套与袖口，左右对照。 |
| `01_endfield_glass_bloom.png` | 上下对照折射亮线、灯柱、火焰和玻璃轮廓。 |

玻璃取样框为 1440p 原图的 `[1120,540,1336,636)`。以显示亮度超过 140 的部分作为权重，求每列高光重心。仅统计相邻两列均有高光的列对。
两组分别有 212 和 205 对，垂直位移 P95 为 1.01 和 0.51 像素。该指标针对局部亮线的平滑程度，移动画面的时间稳定性仍需结合成片观察。

### 技术文章选题

1. **深色布料的受光分离**。以腰背和双袖为例，展示阴影漫反射、镜面和材质轮廓光的独立控制及暗部取样方法。
2. **玻璃折射的深度边界**。用采样回退路径、亮线重心曲线和原始模型二进制校验说明材质参数的作用范围。
3. **相同输入下的相机与性能验收**。用两种镜距的实测记录解释近景覆盖率对帧时的影响，展示重叠帧校验与分段实机采集。
