# 第三人称物理游乐场

本工程用于验证第三人称操控、动画与物理。
资产随工程携带。独立 Player 可直接运行。

```powershell
& .\build\ninja-msvc-release\AzurePlayer.exe --project .\projects\Core3CShowcase\project.azureproject --resource-root .\build\ninja-msvc-release
```

启动命令在 AzureRender 目录运行。

## 操作

单击窗口聚焦并捕获鼠标。

| 输入 | 操作 |
| --- | --- |
| W、A、S、D | 相对相机移动 |
| Shift | 冲刺 |
| Space | 跳跃 |
| Q、E | 静止时向左或向右转身 |
| 鼠标、滚轮 | 绕看和缩放 |
| Esc | 释放鼠标 |

沿中道走过台阶、门框和斜坡。
左侧高低台用于连续跳跃，右侧橙箱用于推撞。
立柱旁转动镜头可观察镜臂收缩和恢复。
地面每个主格边长 1 米，细线间距 0.1 米。
橙箱与深色箱的质量分别为 30 千克和 180 千克。
两箱的形状和尺寸相同，可用来观察推力限制。

## 验收回放

使用[输入路线](replay/course.json)运行 766 帧回放。
运行报告可观察位置、速度、动作与镜头状态。

```powershell
$run = python -B .\tools\artifact_cleanup.py --new-run core-3c-replay --planned-bytes 67108864
& .\build\ninja-msvc-release\AzurePlayer.exe --project .\projects\Core3CShowcase\project.azureproject --resource-root .\build\ninja-msvc-release --headless --fixed-frame-step --capture-fps 60 --smoke-frames 766 --game-actions .\projects\Core3CShowcase\replay\course.json --runtime-report (Join-Path $run runtime-report.json)
```

## 资源与接入

Quaternius 人形与动作采用 CC0 1.0。
角色穿着短外套与长靴，马尾和左右衣摆各有一条弹簧骨链。
八个片段覆盖站立、步行、冲刺、跳跃三阶段和左右转身。
骨骼与碰撞体配置见[角色绑定](rig.json)。
来源、许可与摘要见[资产清单](ASSET-SOURCES.json)。
系统装配见[引擎接入指南](../../docs/runtime/reusable-3c-physics-module.md)。
控制器与相机参数见[角色移动、推箱与跟随镜头](../../docs/runtime/modern-movement-camera.md)。

## 步态与跳跃

站立状态 `gait` 独立播放待机片段。
水平速度超过每秒 0.55 米时，`stride` 从迈步相位开始混合站立、步行和冲刺。
速度低于每秒 0.09 米时，角色回到站立状态。
主动跳跃由起跳阶段或离地后的上升速度触发。
从边缘踏空时，下降速度超过每秒 1.05 米才进入腾空状态。
这段缓冲让角色在起点贴地时保持站姿。

跳跃时左膝抬起，右臂屈肘前摆。
[动作生成脚本](bake_jump.py)按跳跃阶段混合跑步片段中的反向摆臂。
脚本只处理双侧锁骨、上臂、前臂和手的旋转轨道。
起跳时逐步增加混合权重，腾空时保持屈肘，落地时逐步回到原片段。
在引擎目录运行以下命令，可用 Git 中的固定输入重建动作并逐字节核对工程模型。
离线核对依赖 Python 和 NumPy。

```powershell
python -B projects/Core3CShowcase/bake_jump.py
```

使用人形生成器产出的硬底靴模型时，传入 `--source` 指定输入文件。
用 `--output` 指定全新的 GLB 路径，可单独导出动作。
导出后按 [资产清单](ASSET-SOURCES.json) 核对摘要。

## 马尾与衣摆

马尾以头部为锚点，左右衣摆随骨盆移动。
弹簧骨每秒求解 120 次。惯性控制角色位移传给各骨节的比例。
角色前进时，重力让链条垂下，阻尼抑制急停时的反弹。
局部坐标的负 Y 轴指向脚底，负 Z 轴指向背后。

| 骨链 | 刚度 | 阻尼 | 惯性 | 局部重力 |
| --- | ---: | ---: | ---: | --- |
| 马尾 | 145 | 36 | 0.1 | `[0, -27, -5]` |
| 左右衣摆 | 140 | 20 | 0.026 | `[0, -18, 0]` |

调参时同步更新 `rig.json` 和 `assets/locomotion.json` 中的 `springBones`。
检查运行报告中同一条链的第一节末端和最后一节末端的高度差。
按慢走、接触箱体、制动和转身分段观察，可区分短时回摆和持续横翘。
