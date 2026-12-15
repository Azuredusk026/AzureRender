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

`graphicsRequest()` 只在隔离控制器内返回请求值，包含项目质量名、`render.scalePercent` 和垂直同步状态。正式界面沿用 6850。播放器窗口内的实体鼠标输入、整包重启读回、渲染目标重建和质量切换效果仍待验证。

## 控件布局和指针交互

调度 7793 和 7794 使用 Release 构建的 `AzureRuntime.lib`，以及与 6850 摘要相同的 RmlUi 和 Lua 动态库。探针加载正式 `timer.rml` 的隔离副本与配套字体，在预览工具中追加质量按钮和滑杆样式。窗口和存档由夹具提供。渲染接口采用无 GPU 实现，贴图尺寸使用占位值，验收范围为排版、可见性、命中和控件事件。

调度 7794 与 7800 分别在 1280×720 和 1920×1080 使用 1.0 与 1.5 两种像素密度。每组检查 22 个控件的祖先可见性、边框范围、相互重叠和中心命中，逐一点击设置入口、图形页签、三档质量与关闭按钮。每个目标比例经过十步指针拖动，轨迹单调，表单与百分比标签均依次达到 35%、50%、75%、100%。

### 预览与保存

拖动中实时刷新表单和比例文字，`graphicsRequest()` 保持已提交的值。控件内部松手产生点击事件，回车及失焦也可提交。切换到常规页或关闭面板时提交未保存值。同一次更新中的重复事件合并处理，相同值保持原记录。写入失败时滑杆、文字和请求值均恢复为已保存值。

调度 7800 的四组结果均满足以下条件。

- 三次选档和四次拖动共触发七次内存保存，每次拖动结束各一次。
- 两次方向键将预览从 100% 调至 98%，按回车保存，再次确认保持一次写入。模拟拒写后恢复到 98%。
- 切页与关闭分别保存 97% 和 96%。拖动到控件外松手时，RmlUi 未派发点击，界面显示 35%，已提交值仍为 96%。焦点移到关闭按钮后收到两个失焦动作，最终只保存一次 35%。该路径的提交依赖后续失焦或确认。

本机记录位于 `build/runs/20261215-120328-room-c43-gameui-71d501/`。其中 `dpi/result.json` 记录调度 7794 的 43 次内存保存请求，`boundary/result.json` 记录调度 7800 的点击、轨迹、按键与边界结果。调度 7796 的探针将焦点切换事件与首个方向键放在同一帧，键盘检查失败。调度 7797 分帧记录真实焦点事件和按键后通过。

在 Windows 使用下列命令复验。`$run` 指已登记预算的独立目录，输出子目录须为新路径，编译由共享队列调度。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_graphics_probe --installation build/current/room-ui401/candidate-6820 --build build/ninja-msvc-release --output "$run/dpi"
```

## 图形设置跨进程存档

调度 7814 使用六个独立进程，逐个打开同一份专用测试档。测试程序回放调度 7800 在 1280×720、密度系数为 1 时记录的滑杆数值轨迹，按确认动作提交。隔离 Lua 控制器经测试适配器调用运行时的 `ProjectSaveStore::read` 和 `ProjectSaveStore::write`。适配器只传递图形设置的三个整数。界面节点与输入动作由测试程序提供，完整播放器的脚本绑定、窗口和渲染设备属于后续验收范围。

| 进程操作 | 尝试写入 | 成功写入 | 退出时读回 |
| --- | ---: | ---: | --- |
| 新建，四次选档和五次连续拖动 | 9 | 9 | 中档，75% |
| 重开，确认相同值并切页 | 0 | 0 | 中档，75% |
| 锁定测试文件，拖至 35% | 1 | 0 | 中档，75% |
| 拒写后重开 | 0 | 0 | 中档，75% |
| 解除锁定后拖至 50% | 1 | 1 | 中档，50% |
| 最终重开并确认 | 0 | 0 | 中档，50% |

拖动期间逐步核对百分比标签及上次已提交值，每次连续操作至多写入一次。拒写由 Windows 文件共享冲突触发，错误码为 32。控制器恢复到中档 75%，文件摘要、文件标识及修改时间与锁定前一致。各进程退出后只保留测试档及存档锁文件。

本机记录位于 `build/runs/20261215-121220-room-c44-store-902d9c/store-c20d0b0dfc76423b93fc8f341013789e/store.json`。复验时将 `$storeRun` 设为已登记预算的独立压缩目录，任务名为 `room-c44-store`。每次运行在目录内新建唯一的项目标识与 `test-profile`，显式指定存档根目录。下列命令由共享队列调度。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_graphics_store --installation build/current/room-ui401/candidate-6820 --build build/ninja-msvc-release --run "$storeRun" --events build/runs/20261215-120328-room-c43-gameui-71d501/boundary/result.json
```

## 界面输入与脚本绑定

调度 7834 在 1280×720、密度系数为 1 的独立项目中运行六个进程。测试程序向 `GameUi` 发送指针坐标和按键状态。RmlUi 命中控件后，`InputActions::activate` 登记动作，`GameRuntime::advance` 驱动 Lua 固定步更新。脚本通过 `ScriptBindingHost` 读取表单、操作窗口组件并调用 `ProjectSaveStore`。项目使用隔离的显示脚本、窗口实体和唯一测试档。

- 首次打开为高档 100%。开启垂直同步后，低、中、高三档与 35%、50%、75%、100% 四个比例均可选。切换至中档 75% 后重开，窗口组件和独立存档均保留垂直同步。
- 七次拖动各检查十个中间位置。百分比标签随滑块更新，已提交请求和磁盘值保持稳定。每次拖动结束仅调用一次图形设置保存。重复选中相同档位、切页和关闭均保持原值。
- 六个进程的图形设置保存成功次数依次为 9、0、0、0、1、0。第三个进程锁定测试档，拖至 35% 后收到一次拒写提示，界面与存档保持中档 75%。第四个进程重开确认原值，第五个进程保存中档 50%，最后一个进程核对读回。六个进程的脚本诊断均为零。

测试脚本用 `ui_text` 单独报告 `graphicsRequest()` 的值和 `persist` 的返回值。该观测点只记录控制器请求与保存结果。脚本绑定将 Lua 数组按连续整数索引转换，带字段名的请求表需要按字段传递。项目的 `config/engine-settings.json` 经 `SettingRegistry` 加载，运行时存档由 `ProjectSaveStore` 管理。实际渲染效果须在宿主接收请求后，通过渲染目标、采样和阴影资源核验。

调度 7838 复验两种分辨率与两档密度，四组布局、命中、事件和边界记录均与调度 7800 一致。调度 7831 的编译日志保留了测试常量遮蔽诊断。调度 7834 使用函数局部常量并通过严格编译检查。

本机记录位于 `build/runs/20261215-122042-room-c45-binding-858fa1/`。其中 `bind-a88dea8ad529428a8b468710176e3b78/binding.json` 记录进程、输入、请求、两份存档及代码摘要，`layout/result.json` 记录四组布局。复验时将 `$bindingRun` 设为已登记预算的独立压缩目录，任务名为 `room-c45-binding`。编译由共享队列调度。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_graphics_binding --installation build/current/room-ui401/candidate-6820 --build build/ninja-msvc-release --run "$bindingRun"
```

## 字体路径与布局复核

脚本诊断和界面警告分别统计。调度 7834 的六个进程各有六个字体文件打开失败，连同后续字体缺失提示，共有 5864 条界面警告。该记录仅用于核对输入、脚本请求、窗口组件与存档。控件布局以调度 7838 的短路径结果为准。

调度 7863 使用调度 7838 的同一个探针，锁定 RML、Lua、字体与依赖库，使用 1280×720 和密度系数 1。下表记录工作目录与字体相对路径拼接后的字符数。

| 路径长度 | 字体打开失败数 | 界面警告数 | 与调度 7838 布局记录一致 |
| --- | ---: | ---: | --- |
| 277 至 286 | 6 | 3858 | 否 |
| 246 至 255 | 0 | 0 | 是 |

采样组件实测使用六字符工作子目录，测试项目标识保留完整 UUID。界面与脚本各自要求零警告或诊断。字体路径对照使用无图形设备的布局探针，字体像素效果仍需播放器画面验收。

本机对照结果位于 `build/runs/20261215-122715-room-c46-sampling-994018/fonts.json`，两个工作子目录分别保留 `stderr.gz`。按下节准备 `$events`，将 `$samplingRun` 设为已登记预算的独立压缩目录，任务名为 `room-c46-sampling`。以下命令由共享队列调度。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.test_room_graphics_sampling --installation build/current/room-ui401/candidate-6820 --events $events --build build/ninja-msvc-release --font-run "$samplingRun"
```

## 场景采样比例请求

隔离工具 `room_graphics_sampling.py` 在内存中复制 `room.azurelevel`，为唯一的 `room-display-window` 实体添加版本为 1 的 `azure.scene-sampling`。字段 `scalePercent` 默认值为 100，取值范围为 35 至 100 的整数。窗口缺失、重复或场景已有采样组件时，组装中止。

控制器在读取有效图形档或保存成功后，检查窗口是否带有采样组件。已保存比例与组件值不同时，控制器向该字段写入已保存比例。拖动预览、写入失败、同值确认及单独切换画质均保持采样比例。三档画质仅记录项目选择。显式配置优先级由宿主处理。

协议复验使用 6850 随包 Lua 库，窗口组件与存档服务在内存中模拟。198 组画质和比例组合分别覆盖垂直同步开关，共检查 396 组有效档加载、重复重开、拒写和恢复提交。另行检查 10 份无效档、缺少可选组件的窗口，以及调度 7834 的七段拖动轨迹。70 个中间位置均保持已提交比例。

本机收据为 `build/runs/20261215-122715-room-c46-sampling-994018/protocol.json`。以下命令只在内存中组装候选。

```powershell
$events = 'build/runs/20261215-122042-room-c45-binding-858fa1/bind-a88dea8ad529428a8b468710176e3b78/binding.json'
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.test_room_graphics_sampling --installation build/current/room-ui401/candidate-6820 --events $events
```

## 真实组件与宿主比例解析

调度 7880 在 1280×720 的隔离界面运行七个进程。探针核验宿主清单、606 份源码、两份生成头和 197 个对象的摘要。36 个重编对象中，播放器主入口由测试入口代替，其余 35 个重编对象与 161 个复用对象按宿主顺序链接。组件通过 `installComponents` 安装，脚本通过 `ScriptBindingHost` 读写。每步核对 `ProjectSaveStore`、实体组件和宿主函数 `resolveSceneSamplingSettings` 的结果。

| 进程 | 更新步数 | 宿主解析比例 | 图形设置保存结果 |
| --- | ---: | --- | --- |
| 新建及交互 | 116 | 100%、35%、50%、75%、100%、75% | 成功 9 次 |
| 重开及同值确认 | 72 | 75% | 零次 |
| 锁定图形档后拖至 35% | 58 | 75% | 拒写 1 次 |
| 拒写后重开 | 72 | 75% | 零次 |
| 解锁并拖至 50% | 58 | 75%、50% | 成功 1 次 |
| 最终重开 | 72 | 50% | 零次 |
| 独立无效档 34% | 46 | 100% | 保留无效档原值 |

494 个更新步骤中，组件读回值与宿主解析值逐步一致。七段拖动共 70 个中间位置，已提交比例与存档均保持稳定。六个正常流程的进程共享唯一测试项目，垂直同步保持开启。无效档使用独立项目和目录。七个进程各自的脚本诊断数、界面警告数均为零。

组件验证器接受 35 至 100 的全部整数，拒绝 34、101、50.5、字符串与布尔值。每个进程分别验证命令行层显式指定 100% 和 42% 时的覆盖结果，清除覆盖后恢复实体请求。移除组件后采用测试场景设定的 63%，重新安装组件后采用默认 100%。

这些结果覆盖宿主在 CPU 上选择比例的过程。实际场景目标分配、视口、输出、升频滤波、抗锯齿样本数和阴影效果需要单独的 GPU 证据。

本机收据位于 `build/runs/20261215-124323-room-c46-sampling-ad10d6/s8a4fd/binding.json`。复验使用已登记预算的独立压缩目录 `$samplingRun`，编译与测试由共享队列调度。

```powershell
$hostRun = 'build/runs/20261215-122743-core1-display-binding-46190a'
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_graphics_binding --installation build/current/room-ui401/candidate-6820 --build build/ninja-msvc-release --host $hostRun --run "$samplingRun"
```

## 空间升频来源

Recovery 的 `Assets/RecoveryShaderLibrary/` 中，`ffx_fsr1.hlsl` 标识为 FSR 1 `v1.20210629`。`FSRCommon.hlsl` 引入该文件，`EdgeAdaptiveSpatialUpsampling.shader` 与 `FinalPost.shader` 分别调用 `ApplyEASU` 和 `ApplyRCAS`。复验逐项核对四个文件的 SHA-256。版本证据限于恢复工程的着色器源码，发行版实际编译版本、运行分支与锐化参数仍需独立核验。

## 播放器实测与启动回放

调度 7895、7896 使用宿主交接的 `AzurePlayer.exe`，SHA-256 为 `edaacdac1ea841e2842131a3472419727ed21d1eb878f5595557bacaa12ffae6`。测试在公开的双立方体场景副本上挂载隔离图形页、显示脚本与窗口实体。每组使用独立存档根目录。50% 和 75% 采用调度 7880 的存档快照并核对字节摘要，35% 和 100% 采用该轮对应拖动结束时的载荷封装测试档。

无窗口模式通过 `--game-actions` 回放项目按键。测试项目将键码 290 绑定到开关设置，291 和 292 分别选择高档和中档。每组先保存档位，再以同一项目和存档重开并确认相同档位。四组写盘均保持比例，重开后存档摘要、文件标识与修改时间一致。无窗口前端的指针位于画面外，回放器支持按键。鼠标命中证据见调度 7880，播放器内实体鼠标拖动至 GPU 更新的连续验证仍待完成。

| 存档比例 | 第三帧起的场景视口 | 输出尺寸 | 滑块中心横坐标 | 保存后读回 |
| --- | --- | --- | ---: | --- |
| 35% | 448×252 | 1280×720 | 594 | 中档 35% |
| 50% | 640×360 | 1280×720 | 640 | 高档 50% |
| 75% | 960×540 | 1280×720 | 716 | 高档 75% |
| 100% | 1280×720 | 1280×720 | 793 | 中档 100% |

每次启动采集 17 帧。Vulkan 调用记录显示，前两帧采用场景初始尺寸 1280×720，第三帧起按存档比例分配场景视口。逐帧核对场景渲染区域、视口与最终图像拷贝。界面视口始终为 1280×720。图形页在纵坐标 284 的滑块中心与调度 7838 的指针目标相差至多 1 像素。诊断面板与设置页左上角有局部重叠。各轮采样数均为 1，三档画质的实际抗锯齿与阴影效果仍待核验。

### 首次更新的可见性

调度 7889 在第 1 至 4 帧回放打开设置和选择高档的按下、释放动作。第 2 帧面板短暂出现，第 7 帧已经隐藏，存档仍写入高档 75%。该轮作为可见性失败记录保留。

`ScriptBindingHost::commitInitialization` 将初始化期间的界面操作放入 `RuntimeLifecycle::defer`。首次 `update` 中的打开操作立即执行，下次 `beginFrame` 才执行初始化排队的隐藏操作。隔离播放器脚本在 `init` 标记一次性重置，在首次 `update` 处理输入之前完成初始隐藏。

调度 7897 复用 7889 的逐字节相同输入和界面文档。第 7 帧和第 17 帧均可见设置面板、高档选择、75% 滑块及保存提示。无按键重开时，七帧均保持面板关闭，存档仍为高档 75%，场景稳定尺寸为 960×540。调度 7895 和 7896 的四组矩阵使用第 3 帧开始的回放，首步修正的实机复验范围为 75%。所有实机进程均正常退出，卸载后缓冲区和图像计数均为零，脚本诊断和界面警告均为零。

### 播放器复验

调度 7889、7895 和 7896 的收据分别为 `build/runs/20261215-124937-room-c47-1a8040/` 下的 `pab9.json`、`p0fd.json` 与 `pc52.json`。调度 7897 的收据为 `build/runs/20261215-125455-room-c47-7e71d0/pb6c.json`。各次启动目录保留动作、存档、采集清单、图像、运行报告、Vulkan 调用摘录与退出日志。

以下命令分别使用已登记预算的独立压缩目录，任务名为 `room-c47`，由共享队列分片调度。每条命令使用新目录，`$hostRun` 沿用真实组件复验的同版宿主。

```powershell
$py = 'build/reinstall-environment/venv/Scripts/python.exe'
$binding = 'build/runs/20261215-124323-room-c46-sampling-ad10d6/s8a4fd/binding.json'
& $py -B -m tools.npr_room.room_graphics_sampling --installation build/current/room-ui401/candidate-6820 --host $hostRun --binding $binding --run "$firstRun" --first-step --scales 75
& $py -B -m tools.npr_room.room_graphics_sampling --installation build/current/room-ui401/candidate-6820 --host $hostRun --binding $binding --run "$matrixRun" --scales 35 50 75 100
```

## 真实房间的图形页

调度 7929 使用播放器 `edaacdac1ea8` 和 6850 锁定的房间。隔离项目直入 `room.azurelevel`，保留 616 个实体、313 项资源、16 盏灯、8 个脚本、材质模板及原有渲染设置。独立项目标识与存档目录仅用于本次回放。加载过程省略入口场景，启动耗时由正式入口另行验收。

工具逐项核验 3,413 份文件，其中项目锁仅参与核验。1,366 份已批准的介质通过硬链接只读复用，2,046 份文件独立安装。隔离元数据关闭源快照留存，源文件仍校验摘要。调度 7922 的文件数校验和 7925 的环境变量读取均在播放器启动前中止。7929 以 7925 的准备收据重新核对全部输入，复用同一测试档。

| 观测项 | 结果 |
| --- | --- |
| 图形页 | 读取 7880 的中档 50% 存档，四个按键事件打开图形页并保存高档 50% |
| 场景和界面 | 场景 640×360，输出 1280×720，第 7、9 帧滑块中心横坐标均为 640 |
| 渲染 | `antiAliasing=1`，单采样，`multisampleRequested=false`，回退原因为空，放大路径为 `linear-display-spatial-v1` |
| 生命周期 | 9 帧完整解码，脚本及界面诊断通过，进程退出码为 0，卸载后缓冲与图像计数均为 0 |

三档画质当前保存项目意图。原作高档目标为 4 倍多采样、4096 主光阴影和四级级联。房间文档的 `sample` 类型在包含资源时经 `BuiltinRendererCatalog` 选择角色渲染器。固定宿主的主光图集边长为 4096，四个分区各为 2048。每档的实际阴影开关与资源切换仍需单独采集。低比例放大的 FSR 效果也待实测。

本地证据位于 `build/runs/20261215-131548-room-c48-f7cbd0/room/resume/`。核对 `verified.json`、`frames/capture_manifest.json` 和 `frames/frame_000008.png`。末图左上角含诊断叠字，适合验证输入和场景尺寸。原作同镜头对照需要独立采集。

在已登记预算的独立压缩目录内通过共享调度执行，`$hostRun` 和 `$binding` 沿用前节路径。恢复参数 `--resume` 仅接受进程创建前中断的准备收据摘要。

```powershell
& $py -B -m tools.npr_room.room_graphics_live --installation build/current/room-ui401/candidate-6820 --host $hostRun --binding $binding --run "$roomRun" --recovery 'D:/Unity/Unity Project/Recovery'
```

## 多采样与材质模板

隔离候选使用 `render.antiAliasing=4` 选择多采样模式，启动时读取 `render.msaaSamples` 和 `render.multisampleStencil`。默认请求 4 个样本，模板兼容开关默认关闭。启用后，模板写入与比较使用深度模板附件，深度采样使用独立视图。源通道负责模板清空及逐样本测试，解析通道按实际样本数合成颜色，深度取最近值。请求及结果分别记录在 `requestedRasterizationSamples`、`rasterizationSamples`、`multisampleFallback`。

调度 7939 通过单元测试及普通、显示掩码两种解析着色器校验。调度 7950 的 8 个宿主编译单元通过。独立图形测试在 7946 遇到图像标志类型收窄，在 7950 缺少 Vulkan 视图和深度读回链接单元，完整日志保存在 `gpu01.log` 与 `gpu02.log`。

调度 7954 在 RTX 4060 Laptop 上使用 Vulkan 同步验证，核对 32×32 双源槽的 4 倍普通深度、4 倍深度模板和 2 倍深度模板。每组覆盖辅助附件均值、最小深度和最近深度所对应的完整元数据。模板路径先写入模板值，再按模板比较绘制。共核对 147,456 个数值，验证层错误和卸载后的图像、缓冲计数均为零。普通法线附件下，2 倍与 4 倍模板源图像分别占用 81,920 和 163,840 字节。设备支持这两种采样数。缺少 2 倍能力时的拒绝路径由模拟后端覆盖。

调度 7959 逐项核验 448×252、640×360、960×540、1280×720 的四个源附件和两个独立输出槽。每种尺寸均覆盖 2 倍和 4 倍采样。第一槽的显示掩码按样本交替写入 0 和 1，解析结果为半覆盖。第二槽完整覆盖。颜色、法线、最近深度与 R8 掩码共核对 71,331,840 个值，最大源分配为 165,150,720 字节。记录见 `mask01.log`。缩放后的内部目标与最终放大后的输出分别验收。

候选和证据位于 `build/runs/20261215-133042-room-c49-c23fb9/`。按 `review02.json` 核对 `review02.patch`，构建与实测记录为 `unit01.log`、`host-units.json` 和 `gpu03.log`。采样数 3 在注册表整数范围内，应用层仅接受 2 或 4。源码规定无效请求进入单采样回退并记录原因。该分支与完整房间的模板遮挡均待组合播放器复核。

## 重启应用画质

隔离图形页显示“画质（重启生效）”。启动准备工具只读取独立测试项目正式写入的图形槽，核对外层与载荷版本、整数档位及 35 至 100 的整数比例。缺失或无效的载荷保留项目设置。低档使用单采样并关闭主光阴影。中档请求 2 倍多采样和 2048 主光阴影图集，高档请求 4 倍多采样和 4096 图集。主光档位由 `render.mainLightShadowQuality` 指定，取值依次为 0、1、2。

项目显式指定的抗锯齿模式、样本数、模板开关、主光档位和比例分别优先。中档与高档仅在有效抗锯齿模式为多采样时补齐缺省样本数和模板开关。运行中的比例由 `azure.scene-sampling` 发布，启动工具仅保留项目已有的显式比例。项目抗锯齿模式要求 0 至 4 的整数，样本数限整数 2 或 4，模板开关要求布尔值。空间放大开关 `render.spatialUpscaling` 要求布尔值。上述设置的类型或取值有误时停止生成，并报告字段名。

工具用 7929 的高档 50% 存档生成独立的 `engine-settings.json` 与 `display.lua`，原项目、脚本和存档保持原样。7880 的七份存档快照中，拒写前后均为中档 75%，恢复写入后为中档 50%，这六份有效快照均生成中档主光与 2 倍多采样请求。比例为 34 的无效快照保留项目原值。单元测试覆盖 198 组输入、无效档、临时文件、分项覆盖和解除覆盖。

组合源码清单摘要以 `928109c9e5c8` 开头。调度 7971、7976 严格编译通过 17 个单元。调度 7979 用原生设置注册表与场景组件核对 12 组输入，分别加载项目值、施加命令行覆盖和撤销覆盖，36 组通过。测试覆盖启动项锁定、比例在帧边界切换和主光布局报告，输入来自合成测试槽。整包重启后的界面、实际采样、图集和放大效果需由组合播放器验证。组合核验记录见 `build/runs/20261215-133042-room-c49-c23fb9/joint01/verification.json`。

受管证据位于 `build/runs/20261215-142443-room-c410-shadow-9f4832/` 的 `restart/receipt.json`、`reject.json` 和 `matrix/plan.json`。在引擎根目录执行，`$restartRun` 指向新建的受管压缩目录。

```powershell
$params = @('--room', 'build/runs/20261215-131548-room-c48-f7cbd0', '--patch', 'build/runs/20261215-133042-room-c49-c23fb9/review02.patch', '--run', $restartRun)
& $py -B -m tools.npr_room.room_graphics_restart @params
& $py -B -m tools.npr_room.room_graphics_restart @params --matrix 'D:/Unity/Unity Project/Recovery'
```

## 实房组合与原作对照

`matrix/plan.json` 记录三档画质与 35%、50%、75%、100% 的 12 个输入。每组独立生成测试槽和启动配置。计划中的槽由工具合成，已实测组合播放器的组数为 0。七种语言的重启提示已通过 Lua 验证，界面、组件和写盘服务由测试程序模拟，见 `labels.json`。

1. 在受管目录内准备一份隔离房间，逐项核验 3412 份输入。每次启动使用独立的测试存档目录、`save-room-graphics-options.json` 和 `--project-settings`，保留启动前的 `snapshot`。全部采集使用同一项目标识、播放器和资源清单。
2. 以 1280×720、每秒 60 帧的固定步长分别采集两段 9 帧序列。前两帧按下再释放按键，`scene` 触发隐藏界面，`panel` 触发图形页。两段均关闭调试信息。每组进程正常退出后，用 `verify_recording` 核验存档身份、场景及输出尺寸、逐帧解码、脚本、主光图集与级联、模板格式、实际样本数、显示掩码、滑块位置和资源释放。低档的 16×16 占位图对应 0 个活动级联。
3. 从 `runtime.json` 顶层读取 `sceneUpscaling`，核对末帧路径、执行标志、比例、物理渲染尺寸、放大输入及输出尺寸。低于 100% 时要求 `fsr1-easu-rcas`、两段实际执行、锐化参数约 0.2 且回退原因为空。100% 时要求 `native`、两段均未执行、锐化参数为空且原因为 `native-resolution`。采样数和显示掩码从采集清单读取。字段冲突、重复键、非法数值或缺失放大记录均判为失败。
4. 对照图形页时使用高档 100% 的第 9 帧及 `original-graphics-settings.png`。日间对照另取相同条件下关闭面板、完成预热的画面和 `original-day-room-1280.png`。原作窗口截图为 856×511，包含标题栏，配置分辨率为 1280×720。保留原件，标注客户区边界，在客户区相对坐标中核对台灯、窗框、杯沿、耳机和椅背。诊断文字区域单列。
5. 7929 的角色位置、窗框投影、手部动作及窗外光照与日间原图存在差异，且设置面板的页签和画质控件形式不同。构图、动作和光照匹配后再评估对应区域的采样与阴影误差。现有证据仅支持分项核对。

调度 7964 的独立宿主探针按进程累计提交与放大次数。连续观测时，以相邻记录之差核对 EASU 和 RCAS 次数，独立房间进程从零计数。复核 13 份原始读回后，35%、50%、75%、100% 四个目标帧的两段执行增量分别为 1、1、1、0，四个诊断对照均被拒绝。100% 目标帧保留此前累计的四次放大。复算摘要见 `upscaling.json`。

## 组合播放器的分组验收

工具入口为 `tools.npr_room.room_graphics_live matrix`。预检目录为 `build/runs/20261215-143236-room-c411-matrix-186451`，`preflight.json` 记录 24 个采集目标与 7929 的回读结果。每个受管目录只准备一次房间。播放器清单由受检构建提供，`player`、`resources`、`runtime` 为绝对路径，`files` 按绝对路径记录播放器、运行库、着色器与资源的 SHA-256。启动前独立核验清单摘要。

按顺序将以下命令交给调度器。每条命令独占一个时间片。准备阶段输出 `$prepared`，每组依次使用 `scene` 和 `panel`。汇总命令要求全部组通过。

```powershell
$matrix = @('-B', '-m', 'tools.npr_room.room_graphics_live', 'matrix', '--run', $run)
& $py @matrix plan --recovery 'D:/Unity/Unity Project/Recovery'
& $py @matrix prepare --installation build/current/room-ui401/candidate-6820
& $py @matrix record --case q1-s75 --view scene --host $manifest --digest $digest --prepared $prepared
& $py @matrix record --case q1-s75 --view panel --host $manifest --digest $digest --prepared $prepared
& $py @matrix summarize --digest $digest --prepared $prepared
```

汇总前核对相机、曝光、调色、材质清单、动画、616 个节点状态和 8 次固定步进。第 9 帧两幅图的任一颜色通道相差超过 3 级时计入界面差分遮罩。设置面板和右上角计时器区域各需超过 50% 的像素发生变化，左侧对照区变化比例须低于 2%。这些阈值用于识别界面切换与场景漂移。

`comparison/results.json` 以同档 100% 隐藏界面的画面为基准，按台灯、杯子、眼镜、衣领、椅背和窗框六个区域报告结果。RGB 使用 0 至 255 编码值，记录逐通道平均偏差和平均绝对误差。亮度按 0.2126、0.7152、0.0722 加权。以原生帧中心差分梯度幅值至少为 12 的像素衡量边缘，缺少边缘时结果为空。细节使用四邻域拉普拉斯绝对值。指标仅用于同场景、同档位的缩放比较。

主光记录包括运行报告、阴影通道计时和按级联推算的图集分区。低档仍会清空占位深度图，通道计时仅证明通道执行。实际视口取证前，`observedViewports` 保持为空。调度 8000 已在隔离源码中编译验证快照采样数读取。验收要求主附件、快照和轮廓掩码样本数一致。接收掩码每样本占两位，半精度存储的 CPU 复算覆盖 2 倍采样的 16 种组合和 4 倍采样的 256 种组合。

## 单因素画面对照

调度 8066 已在预检目录内准备隔离项目，逐项核验 3412 份输入，含 1366 份只读复用介质。项目含 616 个节点，材质模板保持开启。`room/prepared.json` 的 SHA-256 为 `51ebf5acf595812542830d7bd20af6de725db6211942432fbb99c0891477c0b7`。`control-inputs.json` 记录三份单项配置与 `joint04.json` 的源码摘要。当前证据覆盖配置和工具，实房渲染结果待组合播放器采集。

| 对照名称 | 同帧参照 | 唯一覆盖项 | 观察量 |
|---|---|---|---|
| `shadow-off` | 高档 100% | `render.mainLightShadowQuality=0` | 保持 4 倍多采样，核对 0 个活动级联、占位图与局部亮暗像素数 |
| `msaa-off` | 高档 100% | `render.antiAliasing=0` | 保持 4096 图集，核对主附件、快照和轮廓均为单采样，比较边缘梯度与细节 |
| `linear` | 高档 50% | `render.spatialUpscaling=false` | 保持 640×360 场景与 4 倍多采样，核对线性放大路径，分别测量两种放大结果与高档原生帧的差异 |

三组都沿用参照的存档和固定步进。每组只需额外采集隐藏界面的序列。高档 100% 和 50% 的正测须含场景与图形页两种画面。线性对照须报告 `path=linear`、`fallbackReason=no-upscaler`，EASU 和 RCAS 执行次数均为零。低于 100% 的正测仍要求两段放大实际执行。

对照图减去参照图得到有符号颜色偏差。任一通道绝对偏差超过 3 级时计入变化像素。关闭主光阴影的对照另按亮度变化超过正负 3 级分别统计变亮与变暗像素。六个区域内均未观察到超过阈值的变化时，`signalObserved` 为假，画面效果仍需核验。上述指标只用于定位变化。各画质档位之间同时改变采样与阴影，跨档结果仅用于整体观察。

新目录执行一次 `controls` 生成配置。每个 `record` 独立调度，`compare-controls` 生成 `controls/results.json`，十二组正测单独汇总。

```powershell
& $py @matrix controls
& $py @matrix record --case shadow-off --view scene --host $manifest --digest $digest --prepared $prepared
& $py @matrix record --case msaa-off --view scene --host $manifest --digest $digest --prepared $prepared
& $py @matrix record --case linear --view scene --host $manifest --digest $digest --prepared $prepared
& $py @matrix compare-controls --digest $digest --prepared $prepared
```

## 后续验收

- 质量三档与比例 66 个整数值分别保存并读回。切换质量时保持比例及垂直同步。拒绝写入时保持已生效状态。
- 在正式房间的 1280×720 窗口用真实指针依次拖至 35%、50%、75% 和 100%，逐项核对实际渲染目标、视口、输出尺寸与界面命中位置。
- 记录每档实际采样数、主光阴影启用状态、阴影资源及级联数量。设备能力不足时记录实际采用值及原因。
- 保留两轮首击写盘各不超过 25 秒、前台交互和 20 次写盘恢复门槛。原作同输入画面复核单独记录镜头、动作、光照、界面和音频。

## 复验入口

在引擎根目录执行。工具只读打开原作参考、6850 快照及正式五件，结果输出到标准输出。摘要、控件映射或影片定位不符时中止。程序返回成功表示复核过程完成，功能缺口见输出字段 `absentFromGraphicsPage`。

```powershell
$py = 'build/reinstall-environment/venv/Scripts/python.exe'
& $py -B -m unittest tools.npr_room.test_room_parity_audit tools.npr_room.test_room_graphics_options tools.npr_room.test_room_graphics_sampling tools.npr_room.test_room_graphics_live tools.npr_room.test_room_graphics_restart
& $py -B -m tools.npr_room.room_parity_audit --recovery 'D:/Unity/Unity Project/Recovery' --installation build/current/room-ui401/candidate-6820 --delivery D:/Projects/FYP-coordination/FINAL_LAUNCH
& $py -B -m tools.npr_room.test_room_graphics_options --recovery 'D:/Unity/Unity Project/Recovery' --installation build/current/room-ui401/candidate-6820
```
