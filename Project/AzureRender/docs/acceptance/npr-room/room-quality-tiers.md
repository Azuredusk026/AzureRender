# 房间画质档位验收

## 验收范围

[场景画质分级](../../runtime/render-quality.md)由引擎统一定义。
房间沿用版本 1 的图形存档，载荷按版本、档位、百分比排列。
`tier_restart_layer` 只读指定的工程目录和存档根。
它读取已提交的文件，返回一份独立的项目设置。

项目显式指定的档位和单项均保留。
比例由窗口实体的 `azure.scene-sampling` 组件发布。
无档或损坏时，房间使用装配时指定的初始档，默认与原作桌面高档一致。
低档、平衡档和高档的编号依次为 0、1、2，初始比例为 100%。

本机输入来自获准复用的工程副本。
正式入口、影片和用户档案保持原状。
原作档位证据见[效果与交互复核](room-parity-audit.md)。
原作配置可核实，实装运行中的每帧样本数尚无同机位记录。
本机历史采集按[归档成员](#归档成员)定位。读取命令统一使用[本机归档复核](#本机归档复核)中的 PowerShell 函数。

## 独立项目的初始档位

装配图形页和派生启动配置时，向 `assemble_sampling_preview` 与 `tier_restart_layer` 传入同一个 `initial_tier`。
例如，`initial_tier=1` 让平衡档成为无档项目的初始选项。
首次点击同一档位保持空档。
写入成功后，图形页立即更新选中状态，采样比例通过组件发布。
下次启动根据成功提交的档位选择样本数和主光阴影。
进入过渡关卡时，由 `assemble_transition_sampling` 装配的脚本发布已保存的采样比例。

[三组 Lua 复核](#归档成员)复用本机已验控制器和解释器。
每个初始档都覆盖 198 种档位与比例组合、两种垂直同步状态、396 次重新载入和 396 次拒写。
三组共计 1,188 次重新载入和 1,188 次拒写。
输入、UI 和存储服务使用内存夹具，显示效果和实盘读写独立验收。

在引擎根目录用下列命令复算。将 `--initial-tier` 分别设为 0、1 或 2。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.test_room_graphics_options `
    --installation build/current/room-ui401/candidate-6820 --recovery "D:/Unity/Unity Project/Recovery" --initial-tier 1
```

## 本机画质预览

[本机启动工具](../../../archive/npr_room/room_quality_preview.py)使用独立的项目标识、播放器、静态资源、管线缓存和存档。
预览初始为平衡档和 100%。
在房间设置的图形页选择档位，保存后重启生效。
缩放在运行中生效，界面使用窗口原始分辨率。
选择低档可使用单样点边缘滤波并关闭主光阴影。

预览保留启动、资源加载、入口、过渡、房间的关卡顺序。
保留原输入绑定、616 个节点和八个脚本。
自动测量使用的按键和验证脚本仅供隔离测试。
试玩命令只传入项目、资源、独立存档、窗口尺寸及临时项目设置。

准备阶段校验原始工程锁、播放器清单及安装定位标记。
`prepare` 建立独立副本，`install` 创建新的本机版本。
安装器只复制清单所列的项目文件、依赖和显式核准的本机管线缓存。
续传只接受摘要相同的文件子集。
已有存档或已发布启动清单的版本保持原样。
`check` 核对版本和当前项目设置，`play` 在相同核验后启动。
每次重启重新读取该版本已提交的图形存档。
存档损坏时保留原字节，以初始档启动。

### 桌面图形设置

在 `prepare` 阶段添加 `--desktop-panel` 可为新建的交互项目装配桌面图形页。
该页用下拉框选择窗口尺寸和画质，支持七种语言。无边框模式隐藏窗口尺寸行。
比例滑杆在拖动时显示当前值，在[指针松开](../../runtime/editor-game-ui.md)、失焦、切换标签或关闭面板时提交变化。
选择相同的档位和比例时，已有记录保持原样。
桌面布局依赖支持 `data-action-on-release` 的播放器。
已有项目按安装记录继续使用各自的布局。

“初始设置”按原工程的桌面图形设置恢复窗口模式、1920 × 1080、高档、100%、关闭垂直同步和前后台 60、24 帧。
它保留窗口置顶、语言和启动器指定的采样上限。画质档位在重启后生效。
帧率也可通过单独的按钮复位。

恢复前检查窗口、帧率、垂直同步和图形四份存档。
遇到版本或数值不兼容的记录会保留原件并显示错误提示。
帧率、垂直同步、画质与比例、窗口配置按组顺序提交。写入失败时保留已成功的组。
再次恢复仅写入尚有差异的组。

在引擎根目录运行以下命令核验装配、七种语言、198 组档位与比例、396 次重载、396 次拒写和 24 份异常记录。
脚本测试使用内存存储。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.test_room_graphics_defaults build/current/room-ui401/candidate-6820
```

调度 10088 的[控件记录](#归档成员)使用实际 GameUi 和 RmlUi 接口，绘制与存储由夹具提供。
1280 × 720 和 1920 × 1080 分别验证 1 与 1.5 倍界面密度，每个布局核对 168 个控件、53 次点击。四组轨道中点均保存 67%，控件外松开均提交一次。
四组实际位置保存在 `hit08` 的相应尺寸文件中。

调度 10090 生成的测试程序用独立项目标识、真实输入动作、脚本绑定和项目存档服务验证落盘。
[六进程记录](#归档成员)包含首次选择、拖动、拒写、恢复、重开与未来版本检查。
窗口请求由夹具确认，原生窗口和 GPU 输出另验。
十步拖动中原记录保持不变。锁定图形档后，帧率和垂直同步先恢复。
解锁后再次恢复只修改图形和窗口档。重开后四档均保持原始摘要和时间戳。
首次采集的目录检查未识别同名零字节锁文件，随后的位置检查混用了窗口和无边框两种布局。
复算沿用同一程序、脚本和界面，逐一核对锁文件，并按实测行距核验无边框中心位置。

### 桌面图形页与五级入口

[独立项目](#归档成员)含 620 个节点、3,556 份文件和 8 个活动脚本。
[装配复核](#归档成员)对应播放器 `213114d7e8575589e3b3a268a7c8c2f06892dbd1a2e8a5cd7a2c61dee36cc812`。
安装清单包含 18 份公共资源、35 份动态库和 928 个运行着色程序。
测试档初始为空，指针事件由播放器内部发送给实际控件，未发送系统输入。
主光采用接触硬化过滤，平衡档允许不透明材质共享光照。

| 调度 | 档位与主光 | 房间帧 | 67% 帧 | 主视图和快照的多采样源图实际分配 |
| --- | --- | ---: | ---: | --- |
| [10459 首开复算](#归档成员) | 平衡 2×，2048 | 38 | 18 | 37,027,840 与 35,258,368 字节 |
| [10483 复开](#归档成员) | 低档单样点，主光阴影关闭 | 21 | 21 | 两项均为 0 |

以上字节数读取自末帧，场景为 858×482，输出为 1280×720。
前一次启动依次经过 `boot`、`asset-load`、`entry`、`transition`、`room`。
点击滑杆后读回 `[1,1,67]`，展开画质列表并选择低档后读回 `[1,0,67]`。
复开从房间首帧开始使用保存比例，图形档内容与写入时间均不变。
两次共捕获 747 帧，启用 Vulkan 同步验证，EASU 按帧核对，RCAS 累计次数与 EASU 一致，雾体投影匹配，退出时缓冲和图像计数归零。
复开时过渡画面另有 338 帧使用放大。

调度 10459 的播放器退出码为 0，[外层断言](#归档成员)失败。
按钮式界面的帧序和滑块像素范围不适用于桌面下拉菜单。
[原始输入](#归档成员)在展开菜单后额外等待 3 帧。
第 21 个房间帧开始执行放大，缩放查询位于选择画质前。
末帧滑块中心横坐标为 622，白色区域逐像素对应直径 16 像素的圆，共 208 个像素，轨道有效覆盖率 100%。
[复算脚本](#归档成员)按实测布局单独核对滑杆和菜单。原图摘要见 `20261221-000856-room-tier-publication-475414/capture-digests.json`。
进房就绪条件在两次采集中的等待分别为 51.824 秒和 14.490 秒。
采集使用无窗口固定步长和同步验证，计时不适合估计桌面启动速度。

读取两轮的采集收据。对新生成的完整采集目录运行 `room_quality_route` 时，`--desktop` 选择桌面下拉菜单，默认路径核对 69% 的按钮式入口。

```powershell
Read-RoomQualityEvidence "20261221-000856-room-tier-publication-475414/opt-sync-initial-release-proof.json" -ShowText
Read-RoomQualityEvidence "20261221-000856-room-tier-publication-475414/opt-sync-repeat-release-proof.json" -ShowText
```

### 桌面剧情布局

调度 [10494](#归档成员)使用真实 GameUi、RmlUi、Lua 和内存存档。
在 1280×720 与 1920×1080 各取 1 和 1.5 两种界面密度，检查七种语言下的 37 个回看入口及最后四章首读。
每组 931 次按钮命中，合计 3,724 次，裁切和诊断均为零。
脚本在打开章节后跳过正文。完整音视频播放和真实项目存档另行验证。

### 主光过滤与默认输出

`a824fe072` 的[独立构建](#归档成员)核对 4,711 个源文件，链接 34 个目标。
调度 10448 通过 30 项 CPU 测试。
调度 [10451](#归档成员)通过四个 Vulkan 夹具，5 个定宽核共 3,025 次比较，最大绝对误差为 `7.34329e-08`。
[过滤对照](#归档成员)使用独立几何测试场景、2× 共享光照和 2048 主光图集。
调度 10461、10463、10465、10466、10473、10476 每种模式采集 9 帧，10478 复算。
默认模式和前一版播放器的 9 份 PNG 摘要完全一致。
定宽模式保留主光阴影，省去主光深度范围归并。
调度 [10491](#归档成员)开启同步验证，宽 3 纹素的三角核与同参数普通采集的 9 份图像逐字节一致。
这些图像验证默认输出和选项作用，不参与帧耗统计。

### 独立项目实测

[准备收据](#归档成员)记录 3,412 份项目文件，硬链接数为零。
播放器摘要为 `651f60564a40385335bd47e220ab61755b9bc2338a20b04d8b2373836eaa2397`。
安装标记来自 6850，仅用于识别本机安装根。
主程序、35 份动态库、1,011 份着色程序和 18 份公共资源逐项核对。

| 调度 | 入口及存档 | 主光阴影 | 房间帧 | 69% 帧 | 读回结果 |
| --- | --- | ---: | ---: | ---: | --- |
| [9618](#归档成员) | 空档，平衡 2× | 2048 | 33 | 7 | 内部点击比例和高档，保存 `[1,2,69]` |
| [9620](#归档成员) | 复开，高 4× | 4096 | 21 | 21 | 画质档摘要和写入时间保持不变 |

两次都是无窗口实机回放。输入使用游戏界面的内部点击，未发送系统键鼠事件。
完整输出分别有 407、367 帧。
69% 对应 883×497 的场景和 1280×720 的输出，EASU、RCAS 均实际执行。
角色帧从第一帧启用相应的主通道和快照解析。
两个进程没有脚本和显示错误，关闭后缓冲区及图像计数均为零。

9618 的启动缓存为空，进房等待为 49.804 秒。
9620 加载 21,823,878 字节管线缓存，进房等待为 8.327 秒。
等待统计从回放的 250 帧等待结束后开始，保留 60 秒的进房上限。
录制期间的等待量只适用于该测试流程。
9609 在其他播放器运行时超时，未写入画质档。
9612、9614 和 9617 在播放器启动前因设备占用或余量不足退出。

### 低档实机与复开

安装后的预览采用同一组依赖、五级入口及另一份独立测试档。
两次启动均启用 Vulkan 同步验证。
[9694](#归档成员)完成平衡档首开，实际点击比例和低档后保存 `[1,0,69]`。
[9717](#归档成员)从该档重启，画质档内容、大小与写入时间保持一致。
9696 和 9700 在启动播放器前因其他进程占用或可提交内存不足退出。
两次有效回放各自完整捕获 461 和 442 帧，包含 33 和 21 个房间帧。

各档下表采用 69% 比例的末帧，输出尺寸为 1280×720。
多样点内存只统计实际分配的场景与快照源附件。
高档沿用 9620 的普通运行，其余两行采用 9694 和 9717 的同步验证结果。

| 档位 | 实际样本数 | 主视图字节 | 快照字节 | 主光图集 | 活动级联 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 低 | 1 | 0 | 0 | 关闭 | 0 |
| 平衡 | 2 | 38,076,416 | 36,241,408 | 2048 | 2 |
| 高 | 4 | 76,152,832 | 72,482,816 | 4096 | 4 |

低档保留单样点边缘滤波、材质模板、局部光照和 16 像素主光深度占位。
21 个房间帧均无主视图解析、快照解析与轮廓多样点掩码。
从首个房间帧起，内部尺寸均为 883×497。
末帧雾相机匹配，图形页滑块中心位于横坐标 698。
同步验证没有报告资源冲突，退出后图像与缓冲区计数均为零。
此处的验证对象为无窗口输入与图形资源。稳态计时使用独立的无截图回放。

下列命令读取低档和高档两组回放收据，当前试玩档保持原状。

```powershell
Read-RoomQualityEvidence "20261220-033728-room-tier-play-f66e38/proof-sync-initial/proof.json"
Read-RoomQualityEvidence "20261220-033728-room-tier-play-f66e38/proof-sync-repeat/proof.json"
Read-RoomQualityEvidence "20261220-033728-room-tier-play-f66e38/idle-initial/proof.json"
Read-RoomQualityEvidence "20261220-033728-room-tier-play-f66e38/idle-repeat/proof.json"
```

### 本机安装

安装目录为 `build/current/room-quality-preview-84c5f58fc2afa8ec`。
快捷方式为该目录下的 `聪音房间画质预览.lnk`。
它使用引擎目录作为工作目录，调用项目的 Python 解释器。
安装时保留已实测的管线缓存，显卡和驱动不匹配时由引擎验证并重建。
准备项目时按已使用字节与预计新增量核对受管目录配额。安装时按待复制文件的总大小和 32 MiB 临时空间申请预算。
两步均核对预算工具返回的可用字节、预计新增量和保留空间。
启动前从项目根目录执行下列命令可核对安装清单及当前设置。

```powershell
$folder = "build/current/room-quality-preview-84c5f58fc2afa8ec"
$digest = "f7d21f5888a6dfe37df91eb6ce04d8c81a0f1cf2d26d46e43124262c85efafe2"
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_quality_preview check --run $folder --digest $digest
```

将 `check` 改为 `play` 可启动本机预览。
图形档位、音乐、笔记和计时器使用本版本的 `private/save`。
正式发布入口和存档均独立保留。
原作资源和本机运行包不进入版本库。

使用 `--max-msaa` 可以单独限制本次启动的几何采样数。
下列命令按当前档位核对单样点设置，主光阴影、场景比例和已保存的档位保持原值。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_quality_preview check --run $folder --digest $digest --max-msaa 1
```

上限为 1 时，三档都使用单样点加边缘滤波。上限为 2 时，高档使用 2×，平衡档与低档保持原值。
上限为 4 或省略此项时，沿用所选档位的采样策略。
`check` 和 `play` 使用同一启动层，图形页显示项目档位。采样上限不写入图形存档。

同一安装目录提供 `聪音房间画质预览 · 1×上限.lnk` 和 `聪音房间画质预览 · 2×上限.lnk`。
[快捷方式回读](#归档成员)记录两份目标、参数与文件摘要。
安装检查验证了启动参数。下文固定阴影测试中单样点关闭了空间边缘滤波，两种输入的 GPU 耗时分开判定。

调度 9648 在复制期间拒绝一条路径，部分副本未生成启动清单。
复核时逐项路径解析通过，未能单独复现原失败。
安装器先准备目录，再并行复制与复核。
9654 校验已有内容后续传，安装输入共 4,480 项，计 1,251,780,862 字节。
同名文件内容不符、未知路径、重定向、已有存档目录和已发布版本均拒绝续传。

9657 从安装目录校验播放器、资源和房间，确认空档使用平衡档。
[本机工具测试](../../../archive/npr_room/test_room_quality_preview.py)覆盖输入一致性、文件独立性、损坏保留和中断恢复。

### 按次选择光照计算频率

装配时使用 `--shared-lighting` 的预览对符合条件的不透明材质共享光照计算。
`check` 和 `play` 接受 `--per-sample-lighting`，本次运行改为对各覆盖样点独立计算光照。
两者都要核验安装清单中的 32 个共享变体。沿用旧版配置的预览不发送此设置。

该选项可与 `--max-msaa` 组合。前者决定光照计算方式，后者约束几何样点数。
在单样点模式下两者的画面应一致。所有覆盖仅写入启动临时配置，退出后仍按原有档位读档。

## 绘本活动与桌面道具

独立预览可在 `prepare` 阶段加上 `--picture-source <原工程导出目录>` 和 `--picture-progression`。
第一个参数装配绘本和第一节，第二个参数启用完整的两节活动、工作进度和杯具选择。
桌面图形页由 `--desktop-panel` 独立控制。未选择活动的工程保留原场景、音频清单与脚本。

装配器依据用户提供的本地输入核对目录、故事清单、人物动作、语音和材质摘要。
完整活动沿用 616 个场景节点，增加剧情绘本、摆放状态和两个杯具实例，共 620 个节点。
新增 33 条对白音轨和一条音乐，各带独立元数据，合计 3,480 个文件。
安装中只保存本机运行所需的副本。仓库仅保存装配器、校验代码与测试。

### 操作与进度

1. 按顺序完成前十段主线。打开书籍页进入绘本第一节。首次读完后，可放置或撤下绘本。
2. 在书籍页开启活动，使用工作计时器积累进度。每分钟 10 点，累计上限 1,800 点。
   满足首节完成、活动开启和进度达标三个条件后，第二节可用。
3. 完成第二节后，可重读并在普通杯和活动杯之间切换。杯具选择同时作用于桌面和手持状态。
   剧情临时使用的布置在退出时按已保存状态恢复。

`room-unlocks` 记录章节。重读保留主线与解锁次序。
`room-picture-book` 记录摆放选择，`room-mug-cup` 记录普通杯编号 0 或活动杯编号 1004001。
启用活动后，`work-calendar` 的第 3 版记录携带活动开关与进度。正常的旧档路径仍可使用。
拒写时保留上次成功记录，异常格式不覆写。独立预览的项目标识与存档根和正式入口分开。

### 脚本与控件复核

初始两节绘本的组装收据见 `20261220-200753-room-tier-home-ae19b6/book-ready.json`。
在引擎根目录使用已验收研究安装的脚本复核绘本与主线。夹具在内存中读写测试档案。

```powershell
$python = "build/reinstall-environment/venv/Scripts/python.exe"
$trial = "build/current/room-quality-preview-727f3feb7b340a0e"
& $python -B -m unittest tools.npr_room.test_story_chapters tools.npr_room.test_room_picture_pack tools.npr_room.test_room_main_story
& $python -B -m tools.npr_room.test_room_picture_runtime --run $trial --digest 5593a7ba0b4b9bae529ed1c32b79c6e22c7d0f9c386c6fdbeb026c44cb1d4ca2
```

脚本复核覆盖两节各一次首读和重读，合计 66 次对白回调。
两节分别经历 3,069 和 3,564 次脚本更新。检查动作引用、结算与拒写恢复、旧档迁移、
11 种损坏记录、天气恢复以及切换杯具时的显示状态。语音文件在装配时校验，脚本测试不播放音频。

[调度 9925 的控件记录](#归档成员)
采用实际 GameUi 与 RmlUi 事件、测试渲染器和内存存档。
1280×720、1920×1080 各取 1 和 1.5 两个密度。七种语言合计 912 项控件检查和 372 次点击。
各组均无超过 1 像素的裁切，界面诊断为空。
控件和脚本测试独立记录。完整播放器的画面、音频与磁盘存档另行验收。

## 主线与后日谈

独立预览的 `prepare` 命令接受 `--main-story-source <原工程导出目录>`。
[装配器](../../../archive/npr_room/room_main_story.py)按原作 `MainScenario` 编号排列主线第 1 至 33 章和三段后日谈。
同时选择绘本时，两个来源参数指向同一份本地工程。各章节按原有等级门槛及完成记录开放。
教学占用首个回看入口。原有回看操作 34 保留第一段后日谈，新操作 35 对应主线第 33 章。

| 章节 | 原作编号 | 开放等级 | 源行 | 新增语音 |
| --- | ---: | ---: | --- | ---: |
| 主线第 33 章 | 33 | 34 | 1136 至 1147 | 11 |
| 第一段后日谈 | 34 | 35 | 1030 至 1045 | 已装配 |
| 第二段后日谈 | 35 | 36 | 1046 至 1062 | 15 |
| 第三段后日谈 | 36 | 37 | 1063 至 1076 | 12 |

章节顺序取自剧情组主表。对白行号和语音文件名独立核对。
先前已读第一段后日谈的预览档保留回看入口，连续进度停在第一处未读章节。
完成缺少的章节后重新计算连续进度。读取进度和重播都不写入完成记录。
保存失败时保留原有记录及重试入口。未知版本、重复标识和结构异常的已读列表停止推进。

### 主线脚本核验

[本地复核记录](#归档成员)
覆盖教学和 36 个主线编号的 1,148 条指令，逐行核对源行号、指令标识和类型，其中 541 条为对白。
新增 38 段原声共 1,590,179 字节，逐项核对摘要、声道、采样率和音频末页位置。
原生解码报告共 6,112,904 个采样帧，采样率 48 kHz。与两节绘本合并后项目清单包含 3,556 个文件。

[Lua 夹具](../../../archive/npr_room/test_room_main_story.lua)通过房间脚本的真实选择、字幕和动作逻辑，
用内存档案复核七种语言下主线编号 33 至 36 的首读、拒写、重试和分页回看。
合计 56 次阅读、714 次语音请求和 518 次身体状态切换。音频回调走源时长回退。
包含绘本的脚本为 1,031,588 字节。单独装配主线的脚本为 988,912 字节。
这组数据用于核对装配和脚本，画面、实机声音与磁盘写入另行验收。

### 主线入口与回看

独立预览的 `prepare` 命令可同时指定 `--main-story-source` 和 `--script-tables`。
[装配器](../../../archive/npr_room/room_script_data.py)把四类数据绑定到计时实体。
主线、计时播报、点击回应和工后选项各有独立的 [Lua 数据表](../../runtime/scripts-gameplay.md#lua-数据表)。
装配时核对源脚本片段、语音身份和项目内引用。

启用两节绘本和剧情窗景时，控制器为 445,820 字节。
四表的 25,016 个值与源脚本中的同批数据逐项一致。
装配 37 段剧情、190 条计时播报、23 组普通回应和 20 组工后选项。
计时期间的点击对话由[计时交谈装配](room-voice.md#计时交谈装配)提供。
追加 `--rest-voice` 启用[独白与普通回应合包](room-voice.md#独白与普通回应合包)和独白开关。
在此基础上追加 `--small-talk`，启用[跨日启动与休息交谈](room-voice.md#跨日启动与休息交谈)。

`--main-story-source` 可搭配 `--environment-shop` 启用[窗景与环境声共用积分](ambient-access.md#窗景与环境声共用积分)。
该选项核对首次积分来源、七项价格和控制器身份，可单独搭配主线使用。

下表记录本机独立 Player 的五关卡入口。
各次回放使用 1280×720 输出、平衡档、2× MSAA 和共享光照。
测试档等级为 37，预置的已读记录按各批次注明。
房间包含 620 个节点和 8 个活动脚本。

| 任务 | 初始已读数 | 动作及结果 |
| --- | ---: | --- |
| 11796 | 13 | 从第 13 章依次进入第 32 章。逐章跳过，记录增至 33 条。第 13 至 31 章各核对一条原声。 |
| 11805 | 32 | 第 32 章播放第 985、987 行。选择第 990 行后播放第 998、1006 行。跳过后完成记录增至 33 条。 |
| 11765 | 33 | 第 33 章和三段后日谈各核对开篇原声。共 8 次点击，跳过后共 37 条记录。 |
| 11774 | 37 | 重开同一测试档。18 次点击完成分页及四次回看，已读档字节与写入时间保持一致。 |

[逐章收据](evidence/2026-12-23/chapter-entries.json)保留原声、画面、运行报告和存档摘要。
第 32 章已有独立片段证据，矩阵按原版标识去重。
四次回放均通过 Player 校验，脚本和表现错误为空，卸载后资源计数归零。
11765 与 11774 另启用 Vulkan 同步验证。
本批确认入口、开篇原声、跳过和指定回看路径。整章连续演出另行验收。

#### 复测记录

任务 11753 在冷缓存下创建管线，等待步骤超过 60 秒。
任务 11765 和 11774 使用同机缓存通过。冷启动时间单独测量。
任务 11784 在第 15 章返回后等待 9 帧，下一章未能打开。
任务 11796 改为等待 43 帧，并逐次核对磁盘记录。
该批在第 32 章循环语音开始前跳过，整批音频断言失败。
任务 11805 单独经过循环和选项，补齐第 32 章的实机记录。

### 窗景购买与附加剧情

独立预览的 `prepare` 命令在主线来源参数之外接受
`--script-tables --environment-shop --extra-story`。
[装配器](../../../archive/npr_room/room_extra_story.py)核对三组购买条件、音乐、临时布置和窗景。
主线可读时优先进入主线。其余时刻，入口按源表顺序选择已购且未读的附加剧情。

房间沿用[积分账本](ambient-access.md#窗景与环境声共用积分)。
首读完成才追加已读组，保留原有解锁和领取记录。
回看第七页沿用已读主线的入口，附加剧情依次使用 38 至 40 号操作。
损坏的账本或进度阻止读取，写入失败可在剧情末尾重试。

| 原作组 | 购买项 | 源行 | 原声 | 首读任务 |
| --- | --- | --- | ---: | ---: |
| `extra_01` | 水母 | 1148 至 1162 | 11 | 11871 |
| `extra_02` | 城市 | 1163 至 1187 | 16 | 11883 |
| `extra_03` | 极光 | 1188 至 1200 | 9 | 11887 |

[七语脚本测试](../../../archive/npr_room/test_room_extra_story.lua)逐行核对 53 条指令。
首读和回看合计 42 次，覆盖 504 次语音请求及进度拒写后的重试。
36 条录音共 1,505,563 字节。脚本和成品包分别验证。

[实机收据](evidence/2026-12-23/extra-stories.json)采用 1280×720、平衡档、2× MSAA 和共享光照。
隔离档预置等级 37、教学和 36 组主线已读记录、41,000 点工时积分。
任务 11868 领取 10,000 点，按极光、城市、水母的顺序购入三项。
每项 14,000 点，余额 9,000 点，保持水母窗景。

首读各点一次剧情入口，三篇均自动播放至写入进度。
每篇按解码日志核对原声顺序，七个角色部件在采样帧使用相同剪辑。
跨包复测按摘要迁移水母篇结束后的九份存档。
任务 11892 重开后点击 15 次，回看三个开篇并分别跳过，进度及购买档的字节和修改时间均保持一致。

[城市窗景复测](city-window.md#剧情期间的城市显隐)记录两次失败和退出恢复。
任务 11887 中的极光显示为灰白色不透明片。材质、原作同帧与全篇实机回看分别验收。

### 剧情窗景与时段

启用 `--main-story-source` 的独立装配通过[窗景模块](../../../archive/npr_room/room_story_windows.py)处理 `ChangeWindowView`。
模块在项目清单中登记 `storyWindows`，核验房间已有的窗景目录、规则、动画轨道和四个时段节点。
`ScenarioReader` 和 `WindowViewService` 定义指令语义。对白脚本负责发布时段请求，房间时钟负责切换天空、灯光组和后处理。
白天、黄昏、夜间和多云只响应启用指令。独立景物按指令显示或隐藏，动画轨道随之播放或停放。
绘本演出期间优先使用绘本的时段。剧情结束或跳过后，房间时钟按既有设置接管，独立景物恢复原有可见性和动画状态。
剧情指令只影响当前演出，玩家的窗景和天气档案保持不变。

[窗景脚本测试](../../../archive/npr_room/test_room_story_windows.lua)用内存组件和存档驱动两个实际项目脚本。
教学和 36 段剧情共 49 次指令，其中 34 次启用时段、1 次停用时段、14 次控制独立景物。
连续两遍共 98 次，夹具同时核对雨景动画、绘本优先级、多次结束和档案恢复，天气写入为零。
合并两节绘本的 `pomodoro.lua` 长 1,040,309 字节，装配器执行 1 MiB 的脚本大小检查。

2026-12-21 的隔离实机检查使用 37 级测试档，预置前 33 条完成记录。调度 10602 和 10608
在同步验证下通过原房间入口，依次打开主线第 33 章和三段后日谈，开篇取样后跳过。
首读共 8 次控件操作，磁盘完成记录依次增至 34、35、36、37 条。回看共 18 次操作，完成档的字节和修改时间保持不变。

与调度 10506、10510 的同输入图像逐张比较，22 对 1280 × 720 图像中，
主线第 33 章的 4 对图像逐像素相同，菜单、翻页及返回房间的 6 对差别只在时钟。
三段后日谈的 12 对图像均从日间切换到夜景。按显示编码计算 8 位亮度中位数，
窗外由 121.16 降至 61.30，右侧灯罩由 149.92 升至 200.07。
复核依据为 `20261221-000856-room-tier-publication-475414/story-sky-review.json`，亮度采用 RGB 加权系数 0.2126、0.7152、0.0722，
窗外取左上角 (280, 30) 至右下角 (430, 120)，灯罩取 (1170, 225) 至 (1220, 278)，右下边界均排除。
[主包](#本机归档复核)内的 `20261220-052550-room-tier-merge-69d182/window-check.json` 记录脚本级复核。
这些图像只核对候选版本的开篇取样和退出恢复。原作同帧、全篇连读和雨景的实际轨道播放仍需分别复核。
已有安装继续使用各自清单中核验的原项目。

## 2026-12-20 主视图复核

离屏 Player 使用独立安装、缓存和存档，输出为 1280×720。
室内场景有 616 个节点和 8 个脚本。
两次装配各核实 3,412 个输入。
安装包核实 35 个 DLL、1,011 个 SPIR-V 和 18 个公共资源。

| 请求 | 场景尺寸 | 几何样点 | 主光图集及级联 | 两组源图像合计 | 旧配置逐字节一致 |
| --- | --- | --- | --- | --- | --- |
| 低档，边缘过滤 | 1280×720 | 1 | 关闭 | 0 MiB | 9/9 |
| 平衡档 | 1280×720 | 2 | 2048，2 级 | 153.75 MiB | 9/9 |
| 高档 | 1280×720 | 4 | 4096，4 级 | 307.5 MiB | 9/9 |
| 高档，关闭抗锯齿 | 1280×720 | 1 | 4096，4 级 | 0 MiB | 9/9 |
| 高档，样点覆盖为 2 | 1280×720 | 2 | 4096，4 级 | 153.75 MiB | 新组合，单独验证 |
| 平衡档，75% 比例 | 960×540 | 2 | 2048，2 级 | 96.09375 MiB | 9/9 |

两组源图像指主视图和角色不透明快照的多样点附件。
数值取自分配器，不包含其他图像、着色程序或纹理。
平衡档的 75% 场景执行 EASU 和 RCAS，输出保持 720p。
六组共解码 54 帧，均核对模板、解析、雾匹配和保存文件身份。

调度 9460、9462、9492、9494、9495、9496 均启用 Vulkan 同步验证。
每次退出后分配器的缓冲区和图像计数均归零。
调度 9512 的[复核收据](#归档成员)列出各组路径与摘要。
45 帧同条件对照取自先前的引擎录制，原作视觉等价需要独立验证。

### 构建与测试记录

实房播放器 SHA-256 为 `651f60564a40385335bd47e220ab61755b9bc2338a20b04d8b2373836eaa2397`。
[安装清单](#归档成员)标明定位文件和资源来源。
调度 9489 完成 Release 全目标构建，接口检查覆盖 18 项、46 个文件。
[房间测试](#归档成员)通过 51 项，含三档和 66 个整数比例。

非 GPU 测试登记时主仓播放器 SHA-256 为 `5623a786670a81ee0cde6c7ab603980ccba43a5dadc310f2dccfc6b60e6ce8e7`。
[按名称归并的收据](#归档成员)覆盖当时 681 项中的 392 项非 GPU 测试。
9498、9502、9504、9505 首轮有 6 项失败。
9501 隔离临时仓库的 Git 环境，9511 使用已核实的 .NET 9.0.22。
9513 按更新后的着色器清单复查编译契约及目录，392 项均通过。

### 冷缓存记录

9464 在其他档位已有缓存时启动低档，创建材质分类管线耗时 75.57 秒。
此轮超过测试进程时限，保留[原始日志](#归档成员)。
9492 换用空缓存，日志记录 96 项请求和 5 个可用线程。
材质分类管线耗时 16.23 秒，包含装配及采集的播放器进程耗时 68.75 秒。

两次启动的外部负载和缓存内容均有差异。
这些读数只用于定位，稳态性能应在关闭捕获与验证层后单独测量。

## 固定阴影下的几何采样成本

### 试验条件

试验使用同一台 RTX 4060 Laptop GPU、595.79 驱动与上文的 `651f60564` 播放器。
离屏输出为 1280×720，场景比例为 100%，主光图集为 4096，四级联。
项目采用高档。1× 组显式关闭抗锯齿，2× 组只覆盖 `render.msaaSamples`，4× 组采用档位提供的采样数。
1× 使用引擎的单样点不透明路径，低档的边缘过滤另行计量。

每个进程执行 360 帧，固定步长为 1/60 秒，帧率上限为零。
项目保留八个脚本和相同的两次输入事件，打开 GPU 通道计时，关闭画面采集与显式验证层。
每轮跳过前 90 帧，保留其后全部 270 帧。
每轮的 P95 取排序后第 257 个时长。表中各耗时为三轮相应统计量的中位数，单位为毫秒。
超时帧按每帧实际耗时大于 1000/60 毫秒统计，每组共 810 帧。

| 抗锯齿 | GPU 中位 | GPU P95 | GPU 超时帧 | 主机帧中位 | 主机帧 P95 | 主机超时帧 | 多样点附件 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 关闭 | 5.467 | 6.081 | 0 | 5.495 | 8.966 | 13 | 0 MiB |
| 2× MSAA | 13.371 | 13.870 | 36 | 13.384 | 19.581 | 89 | 153.75 MiB |
| 4× MSAA | 24.229 | 25.225 | 810 | 24.166 | 38.772 | 738 | 307.5 MiB |

主机帧包含等待，GPU 与主机工作存在重叠，两列时间分别衡量。
2× 的 GPU 中位耗时比 4× 低 44.8%，两组多样点附件合计减少 153.75 MiB。
2× 的三轮 GPU P95 依次为 13.527、13.870 和 17.565 毫秒，无法保证每帧均达到 60 Hz 预算。
`character-opaque-depth` 和 `character-main` 逐帧求和后，三种配置的中位耗时分别为 4.670、12.364 和 23.134 毫秒。
上述数据限于此设备与场景，缺少原游戏同轨迹的 GPU 时间戳。

### 复算与异常

[九轮收据](#归档成员)的 SHA-256 为 `e4b4940d8a66f4b563794de6b163c325ff54dec91535e9e62a40d4c384126782`。
三轮的调度顺序为 9508、9523、9527，9531、9535、9538，9541、9579、9584。
九次均读取了本地缓存。9508 的 120 个管线请求命中 119 个，其余八轮全部命中。
预热前的管线构建时间与稳态帧分开记录。

9509 和 9567 因设备繁忙在运行前退出。
9515 和 9547 因共享开发缓存变化未计入。
9553 监测到另一个播放器进程，保留记录并排除。
9579 和 9584 额外采样了进程列表，早先各轮仅有缓存及设备负载观测。
`capture` 通道即使在关闭读回时也记录帧末时间戳，工具按命令、输出和计时文件核验采集状态。

下列命令核对九轮统计收据。完整采集目录可用[计时工具](../../../archive/npr_room/room_quality_benchmark.py)按上表顺序复算。

```powershell
Read-RoomQualityEvidence "20261220-012447-room-tier-lab-6cc425/timing-v1.json" -ShowText
```

计时工具的 `--pass-groups` 选项逐帧相加两次样点合并的 GPU 时间，再与本帧不透明绘制、主场景绘制时间相加。
下表取每轮 270 帧的中位数和第 95 百分位，再按相同样点数取三轮中位数，单位为毫秒。

| 几何样点 | 不透明与主场景 | 两次合并 | 四项合计 | 四项合计第 95 百分位 |
| --- | ---: | ---: | ---: | ---: |
| 1× | 4.670 | 0.000 | 4.670 | 5.234 |
| 2× | 12.364 | 0.142 | 12.520 | 13.071 |
| 4× | 23.134 | 0.234 | 23.446 | 24.486 |

各列直接使用本帧的原始计时计算，合计值与各列中位数之和可以不同。
单样点没有多样点合并。四项合计只覆盖指定绘制和合并阶段，完整 GPU 帧耗时见上表。

原始计时与各文件摘要由[复算工具](../../../archive/npr_room/room_quality_benchmark.py)交叉检查。
量化统计、回退拒绝、读回开销和比较分组的合成样本见[单元测试](../../../archive/npr_room/test_room_quality_benchmark.py)。

## 固定样点数的光照对照

复算两样点或四样点的光照开销时，给复算工具加上 `--lighting`。
每个样点数组都要包含数量相同的逐样点与共享光照记录。
两种策略使用相同的播放器、输入摘要、存档内容、主光图集、GPU、驱动与输出尺寸。
记录中需要同时提供实际管线创建日志、启动命令及运行报告。

工具核对进程编号和采样时间、独立缓存的设备配置标识、启动前后的开发缓存清单与附件字节数。
另一个播放器同时运行、缓存未加载或工作量不一致时拒绝统计。
采样期间未观测到其他播放器只能说明相应的采样记录，设备上的其他应用仍可能影响结果。
计时运行采用无窗口固定步长、无帧率限制和无截图的方式。
画面回归和同步验证单独执行。

`medianAcrossTrials` 分别对各轮的中位数与第 95 百分位取中位数。
`relativeGpuReduction` 等于一减去共享光照的 GPU 帧时与逐样点 GPU 帧时之比。
同组比较使用相同的预热帧数，保留每轮的帧数和超出 60 Hz 预算的次数。

### 共享光照逐帧对照

[画面对照工具](../../../archive/npr_room/room_quality_pixels.py)核对高档、多样点主视图、原生 1280×720 输出的成对记录。
同组固定实际样点数、主光、镜头、存档、输入、程序、驱动和安装清单。
验证层须启用同步检查，卸载后图像和缓冲区计数归零。
工具检查每组两次独立启动的九帧 PNG 摘要和透明通道，按原始位置比较所有像素。
每个区域的峰值坐标相对于该区域左上角。区域范围仅用于定位，整帧统计覆盖全部像素。
单样点时要求两端图像文件逐字节相同。

两组图像的区域统计与帧摘要可从主包复核。

```powershell
Read-RoomQualityEvidence "20261220-060156-room-tier-rc-fd9936/diff2.json"
Read-RoomQualityEvidence "20261220-060156-room-tier-rc-fd9936/diff4.json"
```

调度 9773、9771 与 9769、9766 的播放器摘要前缀为 `425c43720620`，均使用 4096 主光图集。
下表对九帧各指标分别取最大值。平均绝对误差按 RGB 三通道计算，百分位和计数按每像素最大绝对通道差计算。
相邻时刻误差变化取两帧有符号误差之差的绝对均值，包含动画引起的变化。
各项使用 8 位显示值，数据只反映此场景内两种光照策略的画差。

| 实际样点 | 平均绝对误差 | 第 99 百分位 | 第 99.9 百分位 | 超过 16 的像素数 | 单通道峰值 | 相邻时刻误差变化 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 0.04667 | 1 | 9 | 308 | 187 | 0.03631 |
| 4 | 0.05128 | 1 | 9 | 246 | 116 | 0.04118 |

两样点首帧的眼镜边缘坐标 (657, 275) 在逐样点路径为 (237, 243, 244)，共享路径为 (81, 56, 70)。
两组的眼镜边缘都出现局部高光差异。需要保留逐样点高光时，保持共享光照关闭。
[单元测试](../../../archive/npr_room/test_room_quality_pixels.py)覆盖双向误差、相邻帧变化、透明通道、丢帧、错误机位与不同样点的拒绝条件。

### 单样点和缩放对照

`808b9dd76` 提供启动项 `render.msaaSharedLighting`。通用复验条件见[多重采样材质](../../runtime/multisample-shading.md#共享光照)。
以下记录使用相同的隔离安装和同步检查。主包收据分别对应单样点和 50% 比例。

```powershell
Read-RoomQualityEvidence "20261220-060156-room-tier-rc-fd9936/diff1.json"
Read-RoomQualityEvidence "20261220-060156-room-tier-rc-fd9936/diff50.json"
```

低档 100% 的调度 10224、10226 以及独立复算 10227 均通过。
共享光照请求在单样点下返回 `no-multisampling`，主视图与快照的多样点附件均为零字节。
九对 PNG 按文件及解码内容完全相同。

平衡档 50% 的调度 10230、10232 与复算 10234 保持两个样点和 2048 主光图集。
两次启动各提交九帧，后七帧均按 640×360 进行场景渲染，经 EASU 和 RCAS 输出至 1280×720。
此时主视图与快照的多样点源图像分别为 20,643,840 和 19,660,800 字节。
后七帧逐帧平均通道误差的最大值为 0.22024，最大绝对通道差的第 99 百分位为 6，第 99.9 百分位为 20。
两个样点时，主光与原生对照组使用的图集不同，按同一比例内的两个光照选项解释差值。

调度 9985、10044 在启动前发现其他程序占用。10215 首次使用单样点配置时，管线缓存为空，任务在 97 秒内部上限处停止。
10223 关闭显式同步检查完成一次预热，随后保留原时限和同步检查取得上述低档记录。
这些结果用于核对画面、资源和降级行为。首次可操作时间与稳态 GPU 帧时各自独立验收。

### 主机进程监测

用于性能结论的光照对照使用 `--lighting --strict-host`。
采样器每 100 毫秒读取一次进程名和编号，只记录符合筛选条件的进程编号。
`monitored_process` 识别以 `Azure` 开头的程序、CTest、Ninja、MSBuild、编译器与链接器。
`processes.json` 的 `policy` 由 `host_policy()` 提供，`pid` 记录本次播放器进程号。
`watch` 的每项按顺序记录启动后的秒数和本次观测到的编号列表。

首尾和相邻采样之间的间隔均须在 500 毫秒内。
除最后一次采样可在播放器退出后得到空列表外，每次采样仅允许本次播放器。
缺少监测范围、策略内容不同或记录中出现其他匹配进程时，严格复算拒绝这轮数据。
`--lighting` 可以复核早期只检查播放器的记录。同一比较组使用同一种监测策略。
未匹配的应用、驱动工作和两次采样之间结束的任务仍可能影响结果。

2026 年 12 月 20 日的调度 9965、9966、9968、9971 与另一批 Vulkan 测试的运行时段重叠。
[四组原始结果](#归档成员)用于复现此项干扰。
严格复算在四组记录上均报告监测范围不完整。正式性能统计单独采集。

## 原作采样与相机后处理

在引擎根目录对本机提供的原作资料执行只读核对。

```powershell
& build/reinstall-environment/venv/Scripts/python.exe -B -m tools.npr_room.room_quality_reference `
    --recovery "D:/Unity/Unity Project/Recovery"
```

[核对工具](../../../archive/npr_room/room_quality_reference.py)读取原作的质量设置、渲染管线、渲染器、脚本、相机组件与诊断日志。
程序不启动原作，不访问玩家存档。
配置表的顺序来自 `GraphicQualityLevel.cs` 和 `SettingService.cs`。
原作脚本将低、中、高映射至 0、1、2。桌面初始设置为高档和 100%，移动初始设置为中档和 70%。
档位切换后脚本重新设置渲染比例和垂直同步。

| 原作档位 | 通用质量项 `antiAliasing` | URP 资源 `m_MSAA` | 主光阴影 | 有效分界比例 | 附加灯模式编号 | 附加灯图集 |
| --- | ---: | ---: | --- | --- | ---: | ---: |
| 低 | 0 | 1 | 关闭 | 无 | 2 | 1024 |
| 中 | 0 | 2 | 2048，两级 | 0.44709405 | 2 | 1024 |
| 高 | 4 | 4 | 4096，四级 | 0.067、0.2、0.467 | 1 | 4096 |

三档的 URP 阴影距离均为 10。低档保留的主光图集配置值为 256，阴影使能位为关。
渲染器资源按 GUID 分别关联 8、9、9 个特性。低档注册一个全屏材质，中档和高档各注册两个。
这些记录只表示资源配置。`Evidence/fullscreen-shader-reconstruction.json` 将工程中的全屏图识别为功能重建。
原作运行中各材质的可见贡献仍需通过同帧实测核对。

| 观测 | 可确认范围 |
| --- | --- |
| `Evidence/OriginalGameCapture/capture-manifest.json` | Windows 截图记录的设置为高档、最大渲染比例，配置分辨率为 1280×720。 |
| `Evidence/mcp-main-camera-components.json` | 复原工程的主相机允许 MSAA，并启用后处理。 |
| `ReferenceProbe/reference-sky.log` 与 `reference-player-third.log` | 两份日志的 326 条相机记录逐条相同，只计一次。主相机报告 FXAA 和已启用的后处理，深度纹理 1024×768，不透明场景纹理 512×384。 |

窗口截图与相机诊断属于不同采集。相机序列没有同时记录渲染比例、质量档、颜色附件样本数或 GPU 帧耗时。
由此可以确认高档配置请求 4×，尚不能确认每张原作截图均同时执行 4× 和 FXAA。
引擎的几何样点、空间边缘滤波与放大分别验收。跨管线性能比较需要同设备、同输出尺寸与同步输入的双方有效帧时。

## 内部渲染尺寸切换

[运行选项](../../runtime/render-quality.md#运行中调整内部渲染尺寸)由项目在启动时选用。
计时对照只改变 `render.reuseScalePipelines`，默认关闭。
两种策略使用同一独立播放器，同一对照内的缓存输入完全相同。
正式交付和研究安装保留各自的运行配置。
本项使用独立收据，复算命令见[收据复核](#收据复核)。

### 输入与测量

播放器摘要为 `6b2f83b566935dfa80b0bbff25cba7220003b13a431e99c30ce4b7ab46a750a3`。
使用 RTX 4060 Laptop GPU、交流供电、1280×720 离屏输出和 1/60 秒固定步长。
项目加载启动、资源、入口、过渡和房间五个关卡，房间有 620 个节点和八个脚本。
每组使用独立测试存档，显示钟固定，音乐关闭自动播放。

首开无图形档，采用平衡档和共享光照，实际为 2× MSAA、2048 主光图集和两级联。
在游戏界面点开设置，点击滑轨中心，再选择低档。
控件以整数提交 67%，图形档先后写入 `[1,1,67]` 和 `[1,0,67]`。
缩放在运行中生效，低档在复开时生效。

按房间内的帧序对齐，第 21 帧首次以 858×482 渲染。
[主机工作时间](../../../src/app/AzureRenderFrame.cpp)采用 `cpuFrame.workSamplesMs`。
它从帧总时间扣除帧槽等待、交换链取图、提交和呈现时间。
重建内部的同步等待仍计入工作时间。

| 采集条件 | 调度和管线复用 | 第 20 帧 | 第 21 帧 | 第 22 帧 |
| --- | --- | ---: | ---: | ---: |
| 同步验证、逐帧截图 | 10821 关 | 81.590 | 9392.387 | 100.511 |
| 同步验证、逐帧截图 | 10824 开 | 84.031 | 84.542 | 102.605 |
| 关闭同步验证和截图 | 10864 关 | 33.601 | 1067.639 | 15.772 |
| 关闭同步验证和截图 | 10867 开 | 12.001 | 41.845 | 5.261 |

表中耗时单位为毫秒。同步验证下，完整重建会再次创建材质和透明管线。
两组管线的创建分别用时 6627.520 和 1962.590 毫秒。
启用复用后，主视图通道和角色管线保持原样，更新渲染目标用时 41.697 毫秒。

关闭验证层和截图时，完整重建的 466 次管线请求全部命中缓存。
启用复用后，338 次请求全部命中，更新目标用时 35.474 毫秒。
第 21 帧的主机工作时间减少 96.1%，仍超过 60 Hz 的单帧预算。
这项试验衡量单次切换，稳态帧率、窗口输入延迟和原作性能需另测。

### 画面、存档与资源

调度 10848 按房间帧序复算两次启动的画面。
首开各 38 帧，后 18 帧启用 EASU 和 RCAS。
复开对照为 10837 关和 10828 开。
复开从首个房间帧起，全部 21 帧均以 67% 运行，实际为单样点，主光阴影关闭。

两次启动共 59 对 PNG，文件摘要相同。
逐帧解码后比较全图 RGBA，共 54,374,400 个像素位置，差异为零。
可用渲染通道的名称与顺序逐帧一致。
异步加载时长随进程变化，过渡画面独立于房间帧比较。

| 检查项 | 首开 | 复开 |
| --- | --- | --- |
| 图形档 | 按序提交两次 | 摘要及修改时间保持不变 |
| 滑轨 | 中心值 67，轨道覆盖 100% | 读取 67，轨道覆盖 100% |
| [分配器](../../../src/rhi/GpuAllocator.cpp)设备本地内存块峰值 | 两组均为 1474.17 MiB | 两组均为 1271.17 MiB |
| 退出 | 同步验证无报错，图像和缓冲区归零 | 同步验证无报错，图像和缓冲区归零 |

调度 10805 使用空管线缓存和完整重建配置。
运行在第一次图形档提交后达到测试进程的 128 秒上限。
此轮保留为失败记录，独立于表中的热缓存对照。
调度 10856 关闭验证层和截图后，338 次管线请求中有 1 次未命中。

调度 10856 新增的 5615 字节计入预热。
10864 与 10867 使用这次预热后的同一份缓存。
两组运行前后的缓存文件摘要均保持不变。

### 合入检查

实机计时使用 `6658f4d16` 加本项改动编译的独立版本。
[多重采样测试](../../../tests/SceneMultisamplingTests.cpp)检查双帧槽、资源回收与不兼容配置。
[设备测试](../../../tests/SceneMultisamplingGpuTests.cpp)在调整尺寸前创建绘制管线。
调整后用两个帧槽读回颜色、法线和最近深度，共校验 147,456 个值。

[设置测试](../../../tests/EngineSettingsTests.cpp)覆盖默认关闭、项目开启和数字类型拒绝。
合入点包含 `3a5f60bdd` 的间接光变更。
调度 10886 的[相关测试](../../../build/maintenance/closure-20261221/room-results/scale/combo04.json)共 15 项，全部通过。
其中四项在 Vulkan 真机上开启同步验证。

[合入版播放器](../../../build/maintenance/closure-20261221/room-results/scale/joint/checked.json)摘要为 `7d4320ae65a6d53b603ae4dd4025b948788e730440a0c40406c3b00a0c3e8f8a`。
调度 10901 和 10907 以 10856 预热后的缓存复核首次启动和复开。
调度 10911 将这两次的房间帧与 10824 和 10828 [逐张比较](../../../build/maintenance/closure-20261221/room-results/scale/joint-pairs.json)。
两版均启用管线复用，59 对 PNG 摘要和全部像素一致，逐帧通道顺序相同。

### 缩放控件与连续操作

房间画质、图形设置和原作对照工具的 13 个测试模块共通过 118 项单元测试。
[设备测试记录](../../../build/maintenance/closure-20261221/room-results/scale/combo04.xml)覆盖 2× 和 4× 双帧槽。
房间的合入版实测覆盖 2× 和单样点。

调度 10916 使用原生 GameUi 和 Lua 控制器驱动[滑块](../../../build/maintenance/closure-20261221/room-results/scale/drags01/review.json)。
中心点击后依次拖到 35%、50%、75%、100%、67%、67%。
60 个中间位置均实时预览，释放前没有提交。
每次释放的提交数依次为 1、1、1、1、1、0。

界面测试采用内存保存回调和模拟采样请求。
只有 75% 的平衡档由原生 ProjectSaveStore 另存为独立实机输入。
调度 10891 在 CPU 测试中复用了[验证脚本](../../../src/app/AzureRenderValidation.cpp)的输入框焦点检查。
点击中心后实际焦点落在 `sliderprogress` 子元素，未通过该前置检查。

调度 10916 另按[桌面播放器](../../../src/app/AzureRenderApp.cpp)的顺序调用 [GameUi](../../../src/runtime/GameUi.cpp)。
滑块拖动后，按左方向键显示 66%，按 Tab 离开控件提交一次。

调度 10927 因测试目录标签不匹配在启动前退出。
调度 10939 改正标签后复核[原生键盘输入](../../../build/maintenance/closure-20261221/room-results/scale/keys03/review.json)。
滑轨被点击后，按左方向键可预览，回车未提交，Tab 离开时提交一次。
用 Tab 选中输入元素后，右方向键预览 67%，回车提交一次。

两次控件测试均使用进程内输入，未操作系统键鼠。
焦点位于子元素时，回车仍需单独处理。

调度 10935 读取 75% 的平衡档，首次进入房间时按 960×540 渲染。
点击滑轨中心后，内部尺寸变为 858×482。
38 个房间帧均以 2× MSAA、2048 主光图集和空间放大运行。
两次尺寸调整保留兼容的渲染通道，交换链重建次数为零。

调度 10939 对 10901 和 10935 的[连续调整结果](../../../build/maintenance/closure-20261221/room-results/scale/multi-compare.json)做全图比较。
起始比例分别为 100% 和 75%，房间前 20 帧均有差异。
两组从第 21 帧起均为 67%，后 18 帧的 PNG 摘要和 RGBA 像素完全一致。
这组检查只比较画面与资源状态，未参与计时对照。

### 收据复核

[切换记录](../../../build/maintenance/closure-20261221/room-results/scale/room-scale.json)包含渲染设置、主机耗时与房间帧摘要。
[解码记录](../../../build/maintenance/closure-20261221/room-results/scale/readback-pairs.json)包含全图比较结果。
[独立检查清单](../../../build/maintenance/closure-20261221/room-results/scale/scale-review.json)关联关闭验证和截图时的原始计时数据。
在保有本机归档的引擎根目录执行以下命令。

```powershell
@'
from pathlib import Path
import hashlib, json, zipfile

root = Path("build/maintenance/closure-20261221/room-results/scale")
def read(name, expected):
    data = (root / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(name)
    return json.loads(data)

proof = read("room-scale.json", "5c4f8828b7ebd080aa55b3367897052ad09daf806deca49a134ea5024a914160")
pairs = read("readback-pairs.json", "54b5f45b595db076c1f478e326cf770531ba83991fbb8cb522661b6747faa5e3")
review = read("scale-review.json", "1626e80c69464e371ec477ecd096f7df151f37b8a5b37bb903fe6add91155183")
if not __debug__:
    raise RuntimeError("需要开启 Python 断言")
for run in pairs:
    phase = run["mode"]
    assert run["files"] == run["frames"] and run["rgba"] == 0
    source = root / f"scale-independent-{phase}.json"
    result = json.loads(source.read_bytes())["results"]
    frames = proof["first" if phase == "initial" else "repeat"]["framePairs"]
    assert len(frames[0]) == len(frames[1]) == run["frames"]
    for index, key in enumerate(("baseline", "reuse")):
        assert [row["rgbaPng"] for row in frames[index]] == result[key]["hashes"]
    print(phase, run["frames"], run["rgba"])

archive = root / "scale-review.zip"
assert hashlib.sha256(archive.read_bytes()).hexdigest() == review["archive"]
with zipfile.ZipFile(archive) as files:
    assert sorted(files.namelist()) == sorted(review["hashes"])
    for key, digest in review["hashes"].items():
        assert hashlib.sha256(files.read(key)).hexdigest() == digest
    times = []
    for side in ("a", "b"):
        case = proof["withoutValidationOrReadback"][side]
        timing = json.loads(files.read(case["tag"] + "/timing.json"))
        work = timing["cpuFrame"]["workSamplesMs"][-case["roomFrames"]:]
        assert work == case["workSamples"] and work[20] == case["resize"]["work"]
        times.append(work[20])
    print(times, round(100 * (1 - times[1] / times[0]), 2))

build = read("combo04.json", "b54e94b4d671d2287bdb13351e2016aaadb73bc8105afd9117557c92e97f54f3")
host = read("joint/checked.json", "d17783726b339d97aa327e562add1e85adeb22055a1503002480f9bdbd12a847")
joint = read("joint-pairs.json", "d2ad048ac4c3b886bd681f863ec42161104aa91efb65aef0a7e78cd37e9f9fbc")
drag = read("drags01/review.json", "ec2635abe2cf0cdcec9593de2e87940f6ae4adc9dca1427b344b4c76acda8318")
assert build["code"] == 0 and len(build["results"]) == 15
assert len([t for t in build["results"].values() if t["label"] == "gpu" and t["sync"]]) == 4
assert all(t["status"] == "run" and not (t["failed"] or t["skipped"] or t["problems"])
           for t in build["results"].values())
assert host["join"] == joint["review"] and host["exe"] in build["binaries"].values()
for phase, count in (("initial", 38), ("repeat", 21)):
    report = joint[phase]
    before = proof["first" if phase == "initial" else "repeat"]["framePairs"][1]
    assert report["after"] == host["exe"] and report["passesEqual"] and report["unload"]
    assert report["monitor"]["sync"] and report["equalFiles"] == len(report["pairs"]) == count
    for left, right in zip(before, report["pairs"], strict=True):
        assert left["rgbaPng"] == right["baseline"] == right["combined"] and right["different"] == 0
assert [p["edits"] for p in drag["changes"]] == [1, 1, 1, 1, 1, 0]
assert all(len(p["preview"]) == 10 for p in drag["changes"])
keys = read("keys03/review.json", "2987b96c7b51ee590acdb224db221d624ad1a0f4353c932c64004f2fb8bc1d3e")
changes = [(p["key"], p["committed"], p["writes"]) for p in keys["keyboard"] if p["key"] != 258 or p["writes"]]
assert changes == [(263, 67, 0), (257, 67, 0), (258, 66, 1), (262, 66, 0), (257, 67, 1)]
other = read("multi-compare.json", "c64f3ef58ec35ab3ea1666789760417f2033069551518e05cba494a9245070ed")
assert [other[k]["job"] for k in ("control", "alternate")] == [10901, 10935]
assert len(other["rows"]) == 38 and all(p["differentPixels"] > 0 for p in other["rows"][:20])
assert all(p["shaEqual"] and p["differentPixels"] == 0 for p in other["rows"][20:])
'@ | & build/reinstall-environment/venv/Scripts/python.exe -B -
```

前两行输出记录类型、对照帧数和有差异的像素数。
最后一行输出两种策略的第 21 帧工作时间与降幅百分比。
复算读取归档内的逐帧摘要和原始计时，原图解码结果见调度 10848、10911 和 10939。

## 本机归档复核

[研究安装复核](../../../build/maintenance/closure-20261221/room-research.md)记录当前播放器、项目清单、回退和实装测试。
正式交付仍使用 6850。采集时的任务编号是归档成员路径的一部分。读取归档只需两个清单和配套压缩包。

| 归档 | 清单 | 压缩包 | 本文对应项 |
| --- | --- | --- | ---: |
| 主包 | [inventory.json](../../../build/maintenance/closure-20261221/room-results/inventory.json) | [evidence.zip](../../../build/maintenance/closure-20261221/room-results/evidence.zip) | 25 |
| 补充包 | [doc-inputs.json](../../../build/maintenance/closure-20261221/room-results/doc-inputs.json) | [doc-inputs.zip](../../../build/maintenance/closure-20261221/room-results/doc-inputs.zip) | 5 |

[归档成员](#归档成员)列出原 30 个引用对应的完整路径。补充包中的 `727f3feb` 项目清单由安装回退文件和封存的运行清单摘要还原。
文件长度为 14,125 字节，SHA-256 为 `727f3feb7b340a0eb3e1c658ee16d2ab0597e42ef4e2ed7d3f1c7106d1f72e32`。
其余四个补充成员直接来自相应任务目录。归档保留收据、脚本、日志、计时和图像摘要。重新测量像素需要相应原帧。

在 `Project/AzureRender` 根目录的 PowerShell 中定义以下函数。它核对清单和压缩包摘要、成员唯一性、字节数及 SHA-256。
默认显示摘要，附加 `-ShowText` 可查看文本。后文的归档命令沿用此函数。

```powershell
function Read-RoomQualityEvidence {
    param([Parameter(Mandatory)][string]$Member, [switch]$ShowText)
    $python = "build/reinstall-environment/venv/Scripts/python.exe"
    @'
from pathlib import Path
from hashlib import sha256
from io import BytesIO
from zipfile import ZipFile
import json, sys

root = Path("build/maintenance/closure-20261221/room-results")
indexes = {
    "inventory.json": "2ecda273ba4eb95b759239aabd98f2d2fb8ec199a36ba7e372a48d67cd87bf85",
    "doc-inputs.json": "a08ce23e36602106829d2c0d618a90fb4df56296dc3b441ab25987a07ef8734c",
}
matches = []
for name, expected in indexes.items():
    content = (root / name).read_bytes()
    if sha256(content).hexdigest() != expected:
        raise ValueError(name)
    index = json.loads(content)
    matches.extend((index, item) for item in index["files"] if item["member"] == sys.argv[1])
if len(matches) != 1:
    raise ValueError("Expected exactly one archived member")
index, item = matches[0]
data = (root / index["zip"]).read_bytes()
if len(data) != index["bytes"] or sha256(data).hexdigest() != index["sha256"]:
    raise ValueError(index["zip"])
with ZipFile(BytesIO(data)) as package:
    if package.namelist().count(item["member"]) != 1:
        raise ValueError(item["member"])
    raw = package.read(item["member"])
if len(raw) != item["bytes"] or sha256(raw).hexdigest() != item["sha256"]:
    raise ValueError(item["member"])
print(raw.decode("utf-8-sig") if sys.argv[2] == "1" else json.dumps(item))
'@ | & $python -B -X utf8 - $Member ([int]$ShowText.IsPresent)
    if ($LASTEXITCODE -ne 0) { throw "Archive verification failed" }
}
Read-RoomQualityEvidence "20261220-012447-room-tier-lab-6cc425/option-starts.json"
```

## 归档成员

在[本机归档复核](#本机归档复核)的命令中将 `Member` 设为下表第三列的完整路径。

| 核验项 | 归档 | 成员路径 |
| --- | --- | --- |
| 三组 Lua 复核 | 主包 | `20261220-012447-room-tier-lab-6cc425/option-starts.json` |
| 控件记录 | 补充包 | `20261220-165853-room-tier-panel-5bff67/hit08/review.json` |
| 六进程记录 | 主包 | `20261220-190621-room-tier-save-789024/s4f96a/proof.json` |
| 独立项目 | 补充包 | `20261221-010320-room-tier-filters-654955/private/quality-preview.json` |
| 装配复核 | 主包 | `20261221-010320-room-tier-filters-654955/book-ready.json` |
| 10459 首开复算 | 主包 | `20261221-000856-room-tier-publication-475414/opt-sync-initial-release-proof.json` |
| 10483 复开 | 主包 | `20261221-000856-room-tier-publication-475414/opt-sync-repeat-release-proof.json` |
| 外层断言 | 主包 | `20261221-000856-room-tier-publication-475414/opt-sync-initial.dispatch.json` |
| 原始输入 | 主包 | `20261221-000856-room-tier-publication-475414/opt-sync-initial/steps.json` |
| 复算脚本 | 主包 | `20261221-000856-room-tier-publication-475414/opt_verify3.py` |
| 10494 | 主包 | `20261221-000856-room-tier-publication-475414/roster01/result.json` |
| 独立构建 | 主包 | `20261221-010320-room-tier-filters-654955/accepted01/receipt.json` |
| 10451 | 主包 | `20261221-010320-room-tier-filters-654955/gpu01/result.log` |
| 过滤对照 | 主包 | `20261220-215003-room-tier-urp-c97871/kernel-review.json` |
| 10491 | 主包 | `20261220-215003-room-tier-urp-c97871/kernel-sync/trace.json` |
| 准备收据 | 补充包 | `20261220-033728-room-tier-play-f66e38/private/quality-preview.json` |
| 9618 | 主包 | `20261220-033728-room-tier-play-f66e38/idle-initial/proof.json` |
| 9620 | 主包 | `20261220-033728-room-tier-play-f66e38/idle-repeat/proof.json` |
| 9694 | 主包 | `20261220-033728-room-tier-play-f66e38/proof-sync-initial/proof.json` |
| 9717 | 主包 | `20261220-033728-room-tier-play-f66e38/proof-sync-repeat/proof.json` |
| 快捷方式回读 | 主包 | `20261220-005043-room-tier-core-ef0d0c/quality-sampling-links.json` |
| 调度 9925 的控件记录 | 主包 | `20261220-121708-room-tier-episode-4700a5/hit02/result.json` |
| 本地复核记录 | 主包 | `20261221-000856-room-tier-publication-475414/e-audit02.json` |
| 复核收据 | 主包 | `20261220-012447-room-tier-lab-6cc425/quality-proof.json` |
| 安装清单 | 补充包 | `20261220-005043-room-tier-core-ef0d0c/host/installed.json` |
| 房间测试 | 主包 | `20261220-005043-room-tier-core-ef0d0c/python-phase1b.log` |
| 按名称归并的收据 | 主包 | `20261220-005043-room-tier-core-ef0d0c/cpu-verified.json` |
| 原始日志 | 补充包 | `20261220-005043-room-tier-core-ef0d0c/tests/low-sync/player.log` |
| 九轮收据 | 主包 | `20261220-012447-room-tier-lab-6cc425/timing-v1.json` |
| 四组原始结果 | 主包 | `20261220-060156-room-tier-rc-fd9936/perf-native-load.json` |
