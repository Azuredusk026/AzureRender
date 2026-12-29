# 风痕沙海

第三人称交互沙漠。Manny 从迎风坡出发，越过第一道沙脊后自动滑入谷地。
落脚压出鞋印，滑行在两侧推起沙埂。停下蓄力可以看清沙浪抹平轨迹的过程。
[雪原](snow.azureproject)使用相同控制和更慢的回填。

## 操作

| 按键 | 动作 |
| --- | --- |
| `W A S D` 或方向键 | 相对相机行走。沿陡坡向下移动时进入滑行 |
| `Shift` | 按住奔跑 |
| `C` 或 `Ctrl` 加方向 | 主动滑行。松开方向后减速停止 |
| `E` | 跳跃，落地压出一圈沙痕 |
| 空格 | 在地面按住蓄力，约 1.1 秒蓄满。松开释放沙浪 |
| 移动鼠标、滚轮 | 环绕角色、调整视距 |
| `Esc`、单击画面 | 释放鼠标、恢复控制 |

向前行走几步，转动镜头观察两侧脚印。沿原路折返可以看到沙痕逐渐变浅。
以角色为中心的 20 米交互窗口只保留覆盖区内的历史。
可行走范围以原点为中心，每轴向两侧各延伸约 62 米。边界附近向外移动会减速。

## 本机开发

从 AzureRender 根目录执行以下命令。资源生成需要 Python 3.11 和 NumPy。
使用具备计算着色器的 Vulkan 设备，以及已编译的 Release Player。

```powershell
python -B projects/dune-sea/authoring/prepare.py
.\build\ninja-msvc-release\AzurePlayer.exe --project projects/dune-sea/project.azureproject
```

雪原入口为 `projects/dune-sea/snow.azureproject`。
[项目文件](project.azureproject)配置输入和系统顺序。
[沙丘关卡](assets/dunes.azurelevel)配置主光、天空、地表、角色和相机。
地表与运动参数分别见[颗粒地表](../../docs/runtime/granular-surface.md)和[系统装配](../../docs/runtime/system-composition.md#地表运动)。
本机试玩目录中的[操作说明](GAME-GUIDE.md)和[启动分辨率](QUALITY.json)随发行工具一起打包。

## 验证

在构建目录选择以下 CTest 用例。GPU 验证、计时与复拍遵循仓库调度规则。

| 用例 | 检查内容 |
| --- | --- |
| `AzureEngine.SurfaceTraversal` | 坡度迟滞、滑行、蓄力、软边界与生命周期 |
| `AzureRender.SurfaceMesh` | 高度源、历史、迁移、接边、面积和扬尘 |
| `AzureRender.SurfaceFieldGpu` | 双通道读回、足迹、侧埂、沙浪和恢复 |
| `AzureEngine.ThirdPerson` | 坡面跟随、输入角度与相机碰撞 |

## 资源来源

角色来自本机 [Core3CShowcase](../Core3CShowcase/README.md) 的 UE5 Manny。
`authoring/prepare.py` 核对原始模型的 SHA-256 后在工程内生成独立副本。
滑行和蓄力使用着陆动作中的双足支撑区间，滑行时另加躯干和双臂平衡。
模型、派生动作和本机清单仅供当前工作区使用。原始工程保持不变。
`local-assets.json` 记录输入和生成文件的摘要。准备工具会保留自行改写的资源。

`authoring/dunes.py` 生成沙丘高度与碰撞网格。
`replay/first-walk.json` 提供固定方向的基础回放。
`replay/journey.py` 将行进与鼠标轨迹转为 Player 输入。
图形原理和参考资料见[开发计划](../../docs/plans/2026-12-29-granular-surface.md)。
