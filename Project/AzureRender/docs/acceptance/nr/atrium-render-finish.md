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
| 交互入口 | 5.32 米 | 9.94 毫秒 | 6.02 毫秒 |
| 原贴栏镜头首次测量 | 0.14 米 | 18.65 毫秒 | 7.03 毫秒 |
| 原贴栏镜头复测 | 0.14 米 | 15.72 毫秒 | 7.27 毫秒 |

原贴栏镜头首次测量超过 GPU 16.6 毫秒预算，复测满足 GPU 16.6 毫秒和 CPU 8 毫秒预算。
交互入口避开衣领，前景护栏仍会压暗衣服并遮挡部分下肢。
