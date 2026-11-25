# 房间剧情界面

## 玩家入口

从启动关卡进入房间，点教学标题开始对白。对白出现期间，点画面可加快文字显示。文字与语音结束后，手动模式下再次点击可继续。自动播放由右侧文字按钮切换。剧本要求触碰角色时，点击目标切换为角色。选项使用原文，教学中看过的选项保留灰色文字，仍可重复选择。剧情结束后恢复房间控件和已有面板状态。

## 画面依据

Recovery Windows 1.17.3 的 `RoomScene.unity`、`StorySystemUI.cs` 和 `SelectionButton.prefab` 提供桌面端的控件层级、锚点、输入和颜色。画布参考尺寸为 1920×1080。三档横屏参照均处于 `CanvasScalerAdjustor` 按高度缩放的范围。

| 控件 | 原版依据 | 房间装配 |
| --- | --- | --- |
| 教学字幕 | `NormalTextParent` 宽 834、高 45，底纹来自 `t_ui_story_comment` | 字幕底纹随逐字文本显隐。简体中文使用房间挂载的 IBM Plex Sans SC Medium。 |
| 主线字幕 | `MainStoryTextMessage` 宽 1014、高 291，顶部内边距 134.45，字号 36 | 底部渐变铺满画面宽度，高度 308。第一章显示未知姓名，其他主线读取当前语言的角色名。 |
| 推进和自动播放 | `TransparentButton` 全屏接收鼠标。自动按钮中心相对画面底部中心偏移 541.5、139 | 文字、语音和推进条件由剧情播放器管理。选项、自动播放和语言菜单处于透明按钮上方。 |
| 选项 | `SelectionButton` 尺寸 978×74，相邻行间距 14，进入时间 0.2 秒 | 常态与悬停分别使用原图集中的两张选项底图，控件沿用各自的剧情动作。 |

## 装配契约

常规房间使用 `tools.npr_room.build_story_room`。输入为带对白原声的房间、章节清单及剧情目录。剧情目录所在的 `source-lock` 还包含 `sprite-catalog.json`，同级资产库中的 `image-catalog/image-catalog.json` 定位原图集。装配器核对图集摘要、裁切矩形和透明边距，输出四张原图及一张平铺底纹，并在 `opening-story-room-receipt.json` 记录来源和产物摘要。

房间线装配 `assets/story-player.rml`、`assets/story-room.rml`、`assets/story-player.lua` 与 `assets/story-room.lua`。源文件均位于示例项目的 `examples/npr-room/`。派生房间保留编译后的 `assets/timer.rml`、`assets/pomodoro.lua`、五张图像和房间字体。关卡的 `azure.game-ui` 组件引用该 RML。预览和 Player 从同一项目读取这份文档。剧情完成、等级、装饰及存档操作仍由房间线提供。

## 验收范围

运行 `tools/npr_room/test_story_player.py --normal-room --verify-dialogue`，提供共用 Player、资源目录、候选房间、章节、剧情目录和新的输出目录。`--editor` 指定同一安装树的编辑器。回放检查首次教学、第一章、语音行序、手动推进、选项重复进入和返回后打开笔记。

三档常态房间参照保存在 Recovery 的 `Evidence/UiResolutionManual`。教学第 9 行和第一章第 96 行的原版同语言、同分辨率帧待采集。字幕的离场淡化、原版跳过按钮、各语言的换行和字体选择仍需逐项核验。正式房间人工复核、Steam 实机与 Pixel 6 采集按项目排期执行。


## 本机记录

批次 2800 使用共用 Release 的两个 Player 进程，从启动关卡进入 1280×720 的简体中文房间。首次教学依次播放 22 段语音，完成工具介绍并返回笔记入口。第二个进程沿正计时升至等级 2，第一章播放 10 段语音。关闭自动播放后，第 96 行在语音播完后保持；点击画面后进入第 97 行。重开剧情记录可播放教学音乐。

同一批次的编辑器通过预览播放进入房间，点击教学入口后载入源行 9 的语音，停止预览后恢复编辑态。两个 Player 和编辑器退出时，缓冲区及图像分配计数均为零。截图和回放摘要保存在界面工作树的 `assets_private/npr-room-ui/validation/dialogue-2800/`。回放报告 SHA-256 为 `6ca874db4d9878a45e88a4647c8ec0303f0906f86b0ace2c4de66b32c6f41937`。主线底纹按原图的 88 像素宽度重复采样，保留顶部边界，合成为 1920×308 的私有纹理。

批次 2806 在带笔记与待办图标的组合房间再次走完上述两个章节及编辑器预览。回放报告 SHA-256 为 `724b1cdb20112dc655ccfa2428c574e533f0ebef880cd4146181444fd0c6bc42`。

## 主线房间回放

主线共用 Release 在包含五种书本和企鹅姿态的房间完成教学 22 段原声、选项重复进入、返回笔记及首章 10 段原声回放。预览复验教学入口，并用教学完成存档核对首章第 96 行手动停留、第 97 行推进及停止返回。[主线实景收据](evidence/2026-11-25/dialogue-interface/main-room.json)记录共用项目、截图及原版参照范围。

## 可玩房间的对白与选项

房间使用界面线交付的四张原图集切片和对白控件。装配命令 `python -B -m tools.npr_room.dialogue_delivery` 接受当前房间、双方共用的书本菜单基线、界面交付房间、来源收据和新输出目录。装配器核对场景、面部模型、图像和动作标识，再合并剧情控制脚本。房间保留十三个章节入口、五种书本布置、企鹅闲谈动画和退出时的对话存档。

批次 2829 从启动关卡进入简体中文房间。首次教学播放 22 段原声，六次选项点击依次为 1、1、2、3、4、1。返回房间可打开笔记。第二个 Player 读取同一档案，使用正计时达到等级 2 后进入第一章，播放 10 段原声。关闭自动播放时，第 96 行在播完后停留，玩家点击后才进入第 97 行。剧情记录可重新进入教学。两个真实窗口标题均为 `AzureRender`。[回放收据](evidence/2026-11-26/room-story-interface/verification.json)

本机工程位于共用生成目录的 `runs/20261126-003115-room-original-story-interface-7e9ab7/room/project.azureproject`。从房间工作树运行 `python -B tools/npr_room/room_runtime.py play --project <工程绝对路径>`。

房间线的对白装配器生成的剧情控制器、关卡、四张原图和两份收据已按字节复核。主线在该控制器上保留平铺底纹、工具入口与双栏笔记。[主线装配复算](evidence/2026-11-26/room-story-interface/main-room.json)登记后续双入口回放与等价范围。
