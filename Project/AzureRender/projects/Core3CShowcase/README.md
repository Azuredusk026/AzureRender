# 第三人称物理游乐场

本工程用于验证第三人称操控、动画与物理。
资产随工程携带。独立 Player 可直接运行。

```powershell
& .\build\ninja-msvc-release\AzurePlayer.exe --project .\projects\Core3CShowcase\project.azureproject --resource-root .\build\ninja-msvc-release
```

启动命令在 AzureRender 目录运行。

## 学徒装卸区

用 `apprentice.azureproject` 启动独立骨架示例。
角色来自 Kay Lousberg 发布的 [KayKit Adventurers](https://kaylousberg.itch.io/kaykit-adventurers)。
模型、贴图和动作采用 [CC0 1.0](KAYKIT-LICENSE.txt)。
[来源清单](KAYKIT-SOURCES.json)记录源文件、版本、摘要与骨骼映射。

学徒有 41 个蒙皮关节。骨架根路径为 `Rig/root/hips`。
左右肢体分别使用 `.l` 和 `.r` 后缀。
模型按 0.72 倍缩放。脚底和脚跟探针由逆绑定矩阵转换到踝关节局部空间。
原生待机、走、跑和三段跳跃占用片段 0 至 5。
片段 6、7 由步行动作重定时，首尾回到站姿。
`assets/apprentice.lua` 在 1.67 秒内平滑转动角色朝向。
第 6 版动画图在 `assets/apprentice.json` 启用姿态惯性化。

工程自带运行资源。离线重建需要 Python、NumPy 和空的受管输出目录。
将固定版本的 `Mage.glb` 放入该目录，或让脚本按清单地址获取。
脚本先校验输入摘要，再生成模型、动画图和来源清单。

```powershell
python -B projects/Core3CShowcase/build_mage.py $work
& .\build\ninja-msvc-release\AzurePlayer.exe --project .\projects\Core3CShowcase\apprentice.azureproject --resource-root .\build\ninja-msvc-release --headless --fixed-frame-step --capture-fps 60 --game-actions .\projects\Core3CShowcase\replay\apprentice.json --smoke-frames 490
```

[输入路线](replay/apprentice.json)覆盖行进、撞箱、跳跃和双向转身。
用运行报告核对七个状态、八个目标片段和箱体位移。
角色控制器、相机和刚体沿用游乐场的系统装配。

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
摆臂阶段处理双侧锁骨、上臂、前臂和手的旋转轨道。
起跳时逐步增加混合权重，腾空时保持屈肘，落地时逐步回到原片段。
在引擎目录运行以下命令，可用 Git 中的固定输入重建动作并逐字节核对工程模型。
离线核对依赖 Python 和 NumPy。

```powershell
python -B projects/Core3CShowcase/bake_jump.py
```

使用人形生成器产出的硬底靴模型时，传入 `--source` 指定输入文件。
用 `--output` 指定全新的 GLB 路径，可单独导出动作。
导出后按 [资产清单](ASSET-SOURCES.json) 核对摘要。

## 落地标定

胶囊底面高于模型原点 14 毫米。
鞋底支撑面在模型空间的高度为 14.5 毫米。
[落地求解器](../../tools/animation_continuity/fit_landing.py)按站姿、骨长和鞋底蒙皮计算腿部旋转。
腾空段只处理低于支撑面的鞋底。
落地段保持骨盆可达，双脚以站姿确定朝向，膝盖沿弯曲平面求解。
脚锁启动条件和地面探针见[落地与脚锁](../../docs/runtime/reusable-3c-physics-module.md#落地与脚锁)。

### 工装角色

`worker.azureproject` 是共用动作骨架的工装变体。
65 个关节驱动人物、长袖、手套和靴子。
工装角色与信使按各自的鞋底顶点标定，摆臂曲线和事件时钟一致。
装卸区的动画图启用惯性化，便于独立复验急停和落地。

[生成脚本](build_worker.py)读取与信使相同的固定动作输入。
生成环境需要 Python、NumPy、Pillow、Node.js 和 Git 历史。
运行 `python -B projects/Core3CShowcase/build_worker.py $work` 生成独立文件。
脚本按摘要读取公开部件，构建时使用 MIT 许可的网格解码器。
[工装来源清单](WORKER-SOURCES.json)记录部件、动作和生成结果。
手臂与护腕取自[信使清单](ASSET-SOURCES.json)中的游侠套装。

### 接触复验

用[动作连续性工具](../../tools/animation_continuity/README.md)回放装卸区输入。
每秒采样 30 帧，跟踪双脚蒙皮顶点和脚锁权重。
从 1 开始编号。第 37 帧检查箱体边缘的支撑。
第 102 帧检查腾空末段，第 103 至 116 帧检查落地和恢复站姿。
两种外观均需在相同事件时钟下通过检查。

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
