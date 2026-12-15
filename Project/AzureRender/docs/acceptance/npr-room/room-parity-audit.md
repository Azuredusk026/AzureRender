# 02 房间图形设置复核

## 验收范围

2026 年 12 月 15 日复核 Windows 交付批次 6850。该版本保留为正式回退基线。图形设置存在两项已复现的功能缺口，分别为渲染质量选择与内部渲染比例调节。画面和交互的完整等价性仍待验证。

| 证据 | 可确认范围 |
| --- | --- |
| 发行版截图与采集清单 | 运行分辨率为 1280×720，窗口截图为 856×511。图形页含渲染质量下拉框和分辨率缩放滑杆。 |
| Recovery Windows 1.17.3 | 桌面设置界面、保存路径、设置生效逻辑和三档渲染管线的静态配置。 |
| 6850 正式影片与装配文件 | 53.7 秒处可见图形页。设置面板列出常规与图形两个页签，21 个按钮和输入框均有项目动作映射。质量与比例均缺少控件和对应动作。 |
| 6850 控制器隔离复验 | 使用随包 Lua 库和正式显示脚本，窗口、输入和存档服务由内存夹具提供。 |
| 6626 与 6800 动作复核 | 两个引擎版本之间有 441 个采样时刻对齐。此项只覆盖版本回归。 |
| 原作与引擎的同输入对照 | 两端的镜头、动作时间、运行参数及输入序列仍需同步采集。 |

## 原作配置

原作资料根目录为 `D:/Unity/Unity Project/Recovery/`。采集清单与 `original-graphics-settings.png` 位于 `Evidence/OriginalGameCapture/`。下表依据 `UnityProject/ExportedProject/ProjectSettings/QualitySettings.asset` 的三个资源标识逐个匹配 `Assets/MonoBehaviour/PC_URP-*.asset.meta` 及对应管线资产。表中数字表示资产配置，运行设备实际分配的纹理尺寸和采样数需要另行核对。

| 画质 | 管线 | MSAA 样本数 | 主光阴影 | 主光阴影图配置 | 级联配置 | 附加光阴影图配置 |
| --- | --- | ---: | --- | ---: | ---: | ---: |
| 低 | Performant | 1 | 关闭 | 256 | 1 | 1024 |
| 中 | Balanced | 2 | 开启 | 2048 | 2 | 1024 |
| 高 | HighFidelity | 4 | 开启 | 4096 | 4 | 4096 |

三个管线的阴影距离均为 10，初始渲染比例均为 1。低档的主光阴影开关关闭，表内列出该档保留的配置值。桌面程序在 `Assets/Scripts/Assembly-CSharp/Bulbul/SettingUI.cs` 中绑定三档质量与整数滑杆，`MyDefine.cs` 指定默认高档和 100%。`SettingService.cs` 保存选项并订阅变化，切换画质时重新应用渲染比例与垂直同步。比例范围为 35% 至 100%，共 66 个整数值。低于 100% 时选择 FSR，100% 时选择自动过滤。

## 输入与实际效果

采集批次 6837 的动作表、临时按键绑定和剪辑区间可定位交付影片的设置操作。以零为首帧，在打开设置、选择 30、恢复默认和关闭设置四个操作之间分别取中间帧。两枚按钮的边框在第 385 和 412 行，横坐标分别取 599 至 643 和 674 至 718。高亮按钮绿色通道均值须大于 150，另一按钮须小于 80。该判据仅适用于此版 1280×720 影片。

| 帧号 | 30 按钮均值 | 60 按钮均值 | 界面选中值 |
| ---: | ---: | ---: | ---: |
| 1260 | 13.67 | 199.46 | 60 |
| 1277 | 195.67 | 35.12 | 30 |
| 1294 | 12.61 | 197.87 | 60 |

影片采用固定步长和每秒 24 帧输出。高亮变化证明界面响应，实际帧率需要独立计时。控制器复验覆盖帧率复位、窗口分辨率选项、垂直同步写入失败、后台帧率失焦提交和重新初始化后的读回。夹具模拟存档，真实写盘和窗口尺寸须由播放器验证。[启动验收](../player-startup-performance.md)中的 20 次写盘针对计时模式。

## 隔离控制器验证

项目工具 `room_graphics_options.assemble_preview` 仅在内存中组合 6850 的显示控制器、项目动作和界面。三档按钮使用项目动作，整数滑杆通过表单值读取。设置存入独立槽位 `room-graphics-options`，内容依次为版本号 1、质量编号 0 至 2 和比例 35 至 100。默认值为高档、100%。切换质量保留比例，垂直同步继续读取窗口控制器。写入失败时恢复已保存选项。高版本存档保留原内容。

隔离用例使用随包 Lua 库和模拟存档，覆盖 198 种质量与比例组合。垂直同步开关各测一轮，共验证 396 次重新初始化读回和 396 次拒写回退。另行覆盖非法值、重复操作、七种语言的标签、帧率复位及隐藏页的输入隔离。

`graphicsRequest()` 只在隔离控制器内返回请求值，包含项目质量名、`render.scalePercent` 和垂直同步状态。正式界面沿用 6850。真实滑杆拖动、物理写盘、重启、渲染目标重建和质量切换效果均待播放器验证。

## 控件布局和指针交互

调度 7793 和 7794 使用 Release 构建的 `AzureRuntime.lib`，以及与 6850 摘要相同的 RmlUi 和 Lua 动态库。探针加载正式 `timer.rml` 的隔离副本与配套字体，在预览工具中追加质量按钮和滑杆样式。窗口和存档由夹具提供。渲染接口采用无 GPU 实现，贴图尺寸使用占位值，验收范围为排版、可见性、命中和控件事件。

调度 7794 分别在 1280×720 和 1920×1080 使用 1.0 与 1.5 两种像素密度。每组检查 22 个控件的祖先可见性、边框范围、相互重叠和中心命中，逐一点击设置入口、图形页签、三档质量与关闭按钮。每个目标比例经过十步指针拖动，轨迹单调，表单与百分比标签均依次达到 35%、50%、75%、100%。每组记录 43 次内存保存请求，覆盖三次选档与四段连续拖动。

证据位于 `build/runs/20261215-120328-room-c43-gameui-71d501/dpi/result.json`。在 Windows 使用下列命令复验。`$run` 指已登记预算的独立目录，输出子目录须为新路径，编译由共享队列调度。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_graphics_probe --installation build/current/room-ui401/candidate-6820 --build build/ninja-msvc-release --output "$run/dpi"
```

## 空间升频来源

Recovery 的 `Assets/RecoveryShaderLibrary/` 中，`ffx_fsr1.hlsl` 标识为 FSR 1 `v1.20210629`。`FSRCommon.hlsl` 引入该文件，`EdgeAdaptiveSpatialUpsampling.shader` 与 `FinalPost.shader` 分别调用 `ApplyEASU` 和 `ApplyRCAS`。复验逐项核对四个文件的 SHA-256。版本证据限于恢复工程的着色器源码，发行版实际编译版本、运行分支与锐化参数仍需独立核验。

## 后续验收

- 质量三档与比例 66 个整数值分别保存并读回。切换质量时保持比例及垂直同步。拒绝写入时保持已生效状态。
- 在 1280×720 窗口依次测量 35%、50%、75% 和 100%。对应的场景目标尺寸为 448×252、640×360、960×540 和 1280×720。逐项核对实际渲染目标、视口、输出尺寸与界面命中位置。
- 记录每档实际采样数、主光阴影启用状态、阴影资源及级联数量。设备能力不足时记录实际采用值及原因。
- 保留两轮首击写盘各不超过 25 秒、前台交互和 20 次写盘恢复门槛。原作同输入画面复核单独记录镜头、动作、光照、界面和音频。

## 复验入口

在引擎根目录执行。工具只读打开原作参考、6850 快照及正式五件，结果输出到标准输出。摘要、控件映射或影片定位不符时中止。程序返回成功表示复核过程完成，功能缺口见输出字段 `absentFromGraphicsPage`。

```powershell
$py = 'build/reinstall-environment/venv/Scripts/python.exe'
& $py -B -m unittest tools.npr_room.test_room_parity_audit tools.npr_room.test_room_graphics_options
& $py -B -m tools.npr_room.room_parity_audit --recovery 'D:/Unity/Unity Project/Recovery' --installation build/current/room-ui401/candidate-6820 --delivery D:/Projects/FYP-coordination/FINAL_LAUNCH
& $py -B -m tools.npr_room.test_room_graphics_options --recovery 'D:/Unity/Unity Project/Recovery' --installation build/current/room-ui401/candidate-6820
```
