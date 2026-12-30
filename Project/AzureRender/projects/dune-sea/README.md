# 风痕沙海

第三人称交互沙漠。Manny 从迎风坡出发，越过第一道沙脊后自动滑入谷地。
沙面随脚掌承重下陷，抬脚后逐渐回填。滑行推起两道宽窄不同的沙痕。
低处有沙雾吹过。停下蓄力可以看清沙浪抹平轨迹的过程。
[雪原](snow.azureproject)使用相同控制和更慢的回填。

## 本机试玩

在 AzureRender 根目录打开 `dist/dune-sea-wind`。保留整个试玩目录。
双击 `game/Dune Sea.exe` 开始游戏。启动分辨率为 1920 × 1080。
打开 `index.html` 可以拖动分界线，查看六组同机位对照。
`DuneSea.mp4` 为连续 24 秒的原生实录。

打开 `detail.html` 可并排查看足迹、滑沙和贴地风沙。
默认播放 16 秒的“足迹回填”。“初触定格”定位第一步触沙的同一帧。
点击“落脚”慢放，点击“回填”放大停步后身后的三枚脚印。
拖动进度条暂停，选中进度条后用方向键逐帧观察。

滑沙和风沙两组近景各长 6 秒。
直行对照的按键与镜头输入相同。横坡重力会改变实际路线。
风沙对照保持静止，只有贴地风沙浓度不同。

`DuneCompare.mp4` 将两组近景依次并排播放，时长 12 秒。
每侧保留原画面中间的 960 × 1080 像素。对照页的“完整画面”可查看全宽实录。

`Footprints.mp4` 以原速连续播放行走和停步回填。
`FootprintCompare.mp4` 前 8 秒以四分之一速度对照落脚，后 11.5 秒原速对照回填。
慢放重复显示实录帧。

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

先用滚轮拉近，俯看鞋底。慢走时可以观察脚跟和前掌依次压入沙面。
向前走几步后松开方向键。从侧面看身后的脚印，十几秒内会逐渐淡去。
站立时，脚下的印痕保持深度。
以角色为中心的 20 米交互窗口只保留覆盖区内的历史。
可行走范围以原点为中心，每轴向两侧各延伸约 62 米。边界附近向外移动会减速。

## 本机开发

从 AzureRender 根目录执行以下命令。资源生成需要 Python 3.11 和 NumPy。
使用具备计算着色器的 Vulkan 设备，以及已编译的 Release Player。

```powershell
python -B projects/dune-sea/authoring/prepare.py
.\build\ninja-msvc-release\AzurePlayer.exe --project projects/dune-sea/project.azureproject
```

编辑器可从工程中心选择 `project.azureproject`，也可以直接执行下列命令。
在层级中选取 `surface` 节点，展开“颗粒地表”。
“回填时间常数”默认为 4 秒。数值越大，离地后的脚印保留越久。
同一个参数也控制滑沟和落地压痕的回填。

风沙浓度设为零即可关闭环境吹沙。沙丘默认风速为每秒 3.4 米，吹向 −22°。
项目中 `crossSlopeSeconds` 设为 0.72，控制滑行时的横向偏移。

```powershell
.\build\ninja-msvc-release\AzureRender.exe --editor-project projects/dune-sea/project.azureproject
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
| `AzureRender.SurfaceMesh` | 鞋底倾角、步速、承重位置、换步、历史迁移、接边与扬尘 |
| `AzureRender.SurfaceFieldGpu` | 压深、压实度、侧埂、沙浪、回填残留和不同帧率下的读回 |
| `AzureEngine.ThirdPerson` | 坡面跟随、输入角度与相机碰撞 |
| `AzureEngine.AssetLevel` | 切换高度源、未知引用和非根节点 |
| `AzureRender.EditorSession` | 组件网格加载、材质变体及重建条件 |

[采集入口](../../tests/granular/capture_journey.py)接收 `--player`、`--run`、`--name` 和 `--mode`。
使用构建树配置的 Python。每次在受管任务内选用新名称。
指定安装包时，另传 `--project` 和 `--resources` 指向包内项目与资源根目录。

| 模式 | 输出与用途 |
| --- | --- |
| `window` | Windows 原生窗口运行完整 24 秒输入，记录相机与角色 |
| `film` | 跳过预热的 36 帧，将后续 1440 帧编码为 1080p60 视频 |
| `control` | 复制工程到受管目录，清空地表的角色引用，运行同一组输入 |
| `steps`、`steps-control` | 慢走后停住，镜头转向脚印。两组各录 16 秒，后者清空地表的角色引用 |
| `slide` | 固定方向前进，先主动滑行，再越过沙脊。记录两段滑行与各自首尾连线的最大水平距离 |
| `wind`、`calm` | 固定机位停留 6 秒。有风使用关卡浓度，无风设为零 |
| `sync` | 在启用 Vulkan 同步校验时执行前 600 帧 |
| `budget`、`profile` | 分别测整帧与逐通道开销，扣除 120 帧预热后统计 480 帧 |

实时模式默认上限为每秒 60 帧，`--rate 0` 用于不限速测试。
机器繁忙时，录制可加 `--producer-rate 15` 限制每秒写出的原图数。
模拟与视频均保持每秒 60 帧。达到缓存上限时保留失败记录，换用新目录复拍。
[路线检查](../../tests/granular/check_journey.py)核对输入消费、动作和轨迹。
[支撑检查](../../tests/granular/check_support.py)读取实际碰撞三角形。
检查滑行、停步和标记为踩地时的鞋底距离。
[画面对照](../../tests/granular/compare_imprints.py)依次接收 `film` 与 `control` 的采集目录。
程序在两组原始帧中投影落脚点、左右滑痕和波峰，复核同一批轨迹的消退。
在双脚同时接地的截面上，另测两侧滑痕与中间沙面的亮度差。

[承重和回填检查](../../tests/granular/check_footprints.py)依次接收 `steps` 与 `steps-control`。
它检查落脚时的亮度变化，再对照停步后脚下的压痕和身后的三枚旧脚印。
两次回放使用相同的角色、机位与风沙，全程保留原始足底采样。

[横坡检查](../../tests/granular/check_slide.py)接收 `slide` 目录。
它比较实际侧向速度与横坡方向，检查偏移幅度、转向连续性和前进方向。
[风沙检查](../../tests/granular/check_wind.py)依次接收 `wind` 与 `calm` 目录。
它核对角色、机位和资源，再测量沙雾覆盖、上身遮挡与半秒间隔的变化。

[变向检查](../../tests/granular/check_steering.py)按相同的物理步比较 30、60 和 144 Hz 回放。
`--keys 30` 输出每秒 30 帧的输入，另两档分别使用 `--keys 60` 和 `--keys 144`。
每档录制 7 秒，帧数为帧率乘以 7 再加上初始帧。
按上述顺序传入三个目录。每个目录包含 `keys.json` 和 `runtime.json` 或其 gzip 压缩文件。

[回看页生成器](replay/review.py)依次接收主片目录、对照目录和一个新目录。
它检查轨迹、成片和原图摘要，按角色位置绘制路线。
离线页面使用同目录下的 `frames` 和 `DuneSea.mp4`。
生成近景对照时，给 `--detail` 依次传入两版滑行、有风与无风的采集目录。
每版滑行由对应的 Player、着色器和项目单独运行。
生成足迹对照时，再给 `--steps` 依次传入原版与新版的 `steps` 目录。
两版需要相同的动作与机位。
测量方法与交付范围见[足迹与回填验收](../../docs/acceptance/granular/2026-12-30-dune-footprints.md)和[滑行与风沙验收](../../docs/acceptance/granular/2026-12-30-dune-wind.md)。

[编辑器检查](../../tests/granular/check_editor.py)接收受管目录、`--editor` 与 `--name`。
程序使用工程副本修改参数，检查错误输入、撤销、重做和保存。
副本迁移到含中文的目录后，重新打开并核对字段。

## 资源来源

角色来自本机 [Core3CShowcase](../Core3CShowcase/README.md) 的 UE5 Manny。
`authoring/prepare.py` 核对原始模型的 SHA-256 后在工程内生成独立副本。
滑行和蓄力使用着陆动作中的双足支撑区间，滑行时另加躯干和双臂平衡。
模型、派生动作和本机清单仅供当前工作区使用。原始工程保持不变。
`local-assets.json` 记录输入和生成文件的摘要。准备工具会保留自行改写的资源。

`authoring/dunes.py` 生成沙丘高度与碰撞网格。
脚本按每个格子的两个实际碰撞三角形检查坡度。
`replay/first-walk.json` 提供固定方向的基础回放。
`replay/journey.py` 将行进与鼠标轨迹转为 Player 输入。
图形原理和参考资料见[开发计划](../../docs/plans/2026-12-29-granular-surface.md)。
