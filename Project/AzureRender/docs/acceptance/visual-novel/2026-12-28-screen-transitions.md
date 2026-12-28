# 视觉小说屏幕转场验收

## 实机对照

Windows 上使用 NVIDIA GeForce RTX 4060 Laptop GPU、Vulkan 与 Debug 宿主。
[车站示例](../../../examples/visual-novel/README.md)从 `pan` 的 1 秒位置进入 `signal`。
入场镜头和角色姿态持续插值，屏幕转场时长 0.6 秒，强度 0.85。
编辑器将曝光、镜头、泛光与颜色查找表固定，按视口矩形读取 RGB。
[读回清单](2026-12-28-screen-transitions-proof.json)记录未经裁切的原始窗口截图、相对路径和 SHA-256。

| 采样 | 实拍帧 | 结果 |
| --- | --- | --- |
| 0 秒 | 离场 `screen-before` | 保留原画面 |
| 0.3 秒 | 关闭屏幕转场 `screen-bypass` | 入场姿态的同时间参照 |
| 0.3 秒 | 交叉溶解 `screen-dissolve` | 与离场和入场参照的平均绝对差分别为 16.62 和 15.58 |
| 0.3 秒 | 灰度擦除 `screen-wipe` | 左侧三分之一区域与入场参照差 1.49，右侧与离场参照差 3.10 |
| 0.3 秒 | 黑场 `screen-black`和白闪 `screen-white` | 通道均值分别为 25.17 和 255.00 |
| 0.3 秒 | 色差渐变 `screen-chromatic` | 与同时间溶解帧的平均绝对差为 13.49 |
| 0.6 秒 | 入场 `screen-after` | 恢复单画面合成 |

误差以 8 位通道值计。擦除采用 `curtain.png` 线性灰度纹理。
两侧误差均小于溶解对照误差的一半。调到终点再回到 0.3 秒，擦除视口逐像素一致。
[GPU 测试](../../../tests/Layered2DGpuTests.cpp)另在 96 × 54 和 151 × 85 下核对线性 HDR 读回、端点、透明度和非法命令回滚。

## 运行证据

[渲染图](../../architecture/layered-2d.md#双画面转场)在同帧采样两张独立的浮点图像。
`layered-2d-previous` 与 `layered-2d-lighting` 均先于 `layered-2d-transition`。
各帧在转场和常规合成中选择其一，随后进入镜头、泛光、调色和界面通道。

| 调度 | 验收内容 | 结果 |
| --- | --- | --- |
| 14837 | 剧本、编辑、资源、Lua、工作台和 GPU 夹具 | 9/9 通过，Vulkan 验证错误和资源残留为零 |
| 14836 | 独立 Player | 285 帧包含 55 帧转场，9 张截图，5 次界面输入 |
| 14838 | 编辑器预览、运行、停止与回拖 | 400 帧包含 86 帧转场，33 张截图，5 次游戏界面输入 |
| 14842 | 工作台鼠标输入 `screen-workbench` | 44 个操作，6 张截图。擦除下拉框、拖动、撤销和重做通过 |

两种宿主均在转场中途存档、读档。排除状态栏后，场景读回逐像素相同。
[宿主回放](../../../examples/visual-novel/tests/test_replay.py)与[工作台输入回放](../../../examples/visual-novel/tests/check_workbench.py)使用正式操作和输入接口。
自动输入经过宿主事件分发，未做人工键鼠复核。

## 初次失败和复测

调度 14829、14832 达到单次编译预算，后续增量构建完成。
调度 14833 的 7/9 中，旧的剧本编写测试程序无法识别遮罩，Windows 还拒绝重命名测试目录。
重新链接并缩短扫描器生命周期后，调度 14837 通过。
目录迁移测试包含遮罩变更的定向失效和中文路径迁移。

原始日志位于 `build/runs/20261228-135220-vn-render-acceptance-dc7f06/`。
`transition-relink.xml` 记录 CTest，`transition-player` 和 `transition-editor` 下的
`summary.json`、`samples.json` 与 `timing.passes.jsonl` 记录输入、图片摘要和逐帧通道。
