# 中庭角色与渲染验收

本机启动入口为 `FINAL_LAUNCH/Atrium.lnk`。运行包包含独立复制的播放器与着色器，并按清单校验输入文件。
`FINAL_LAUNCH/demos/01_endfield_final_report.md` 提供定妆、成片及同机位对照。

## 角色受光

中庭使用角色接收组方向灯。五个布料槽通过 `nprDiffuse.shadowScale` 配置阴影漫反射。
[角色展示配置](../../../tools/endfield_native/atrium-showcase-profile.json) 记录灯光、材质声明和定妆机位。
镜面、自发光、场景辐照及调色沿用工程的材质和渲染设置。

## 路线验收

[演示路线](../../../tools/endfield_native/atrium-showcase-route.json) 包含待机、走路、跑步、转身和急停。
玩家回放驱动 15 条弹簧骨链。实测最短镜距为 2.98 米。
原 780 帧路线供性能与碰撞检查，演示机位用于构图验收。

RTX 4060 Laptop GPU 的 1080p 评分段，GPU 和 CPU P95 分别为 13.81 和 5.74 毫秒。
[结构化结果](evidence/2026-12-12/atrium-render-finish.json) 记录帧范围、布料暗部取样和回归结果。
自由镜头使用解析雾。源机位体积雾的诊断状态为 `camera-mismatch`。
