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
