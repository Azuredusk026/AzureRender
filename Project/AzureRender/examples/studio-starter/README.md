# 夜航信标

在同一个港口场景里，玩家选择航线，给信标输入三次脉冲。
近岸渡船看岸灯，远海观星船等流星。偏离目标会收到杂音。
两条航线共用一个可挂起的项目指令和一个存档槽。

## 从项目中心开始

1. 启动 Windows x64 Release 安装目录的 `bin/AzureRender.exe`。
2. 选「新建项目」，填写新名称和已有的可写父目录。
3. 选「夜航信标 · 插件协作」并创建项目。英文界面显示「Studio starter · Night Beacon」。
4. 点「运行」，在游戏视口接听呼叫。完整操作见[玩家指南](GAME-GUIDE.md)。
5. 点「停止」返回编辑状态。各面板的修改都在新工程内完成。

[项目清单](project.azureproject)声明四个编辑器插件和独立的叙事运行系统。
玩法桥接使用项目 Lua 脚本。Player 使用同一份关卡、资源和运行配置。
每次新建均分配独立项目标识，存档按项目隔离。

## 修改对白和玩法

打开 **Story Writing**，选择 `start` 修改首句，在 `route` 编辑两项选择。
选中 `harbor` 或 `sea`，可把 `OpenMiniCheck` 的 `target` 调到 3 至 6。
目标为 5 时，试试短波、长波、长波。点保存后重新运行。

| 入口 | 用途 |
| --- | --- |
| [关卡](assets/beacon.azurelevel)与[库集](assets/story.azlualibs) | 绑定导演、玩法模块、相机、角色和四张表 |
| [剧本](assets/story.azluadata)与[指令](assets/commands.azluadata) | 定义对话、条件出口和返回字段 |
| [玩法绑定](assets/gameplay.azluadata)与[控制台](assets/console.lua) | 管理 `count`、`power`，回传信号值和匹配结果 |
| [舞台](assets/stage.azluadata)与[导演](assets/director.lua) | 根据剧情游标重建 HUD、动作、岸灯和流星 |

控制台通过 `NarrativeModule.bind` 接收等待请求。
每次输入调用 `frame.progress` 记录进度。读档后从 `work.state` 重建显示。
发送时，`matched` 或 `missed` 决定后续节点。
`power` 与 `locked` 同步写入黑板。变更存档结构时请更新剧情修订号。

## 排版与多语言试看

**UI Hierarchy** 自动打开 [hud.rml](assets/hud.rml)，引用 [hud.rcss](assets/hud.rcss)。
在 **UI Inspector** 启用 **Preview**。选中 `status-bar`，拖动选框后松开。
在 **UI Hierarchy** 点 **Save**。保留控件的 `id`、`data-action` 和 `data-bind`。
`routes` 内只保留一个选项原型，运行时由皮肤生成各行。

在 **Palette** 的 **Mock bindings** 加载 `assets:/bindings.json`。
切换 `zh`、`en` 和 `normal`、`long`，检查对话、状态栏和存读按钮。
[试看表](assets/bindings.json)只改变预览，游戏正文使用中文。

## 角色和混音

在 **Animator Graph** 点「场景控制器」，打开 [pip.azureanim](assets/pip.azureanim)。
`phase` 取 0、1、2 时，身体分别进入 `Idle`、`Talk`、`React`。
`Visor` 层只覆盖 `Body/Eyes`，按同一参数在眨眼和闪烁间切换。
选中过渡线后可修改条件或混合时长。用图上的「保存」写回。

在 **Audio Mixer** 加载 `assets:/Mix.azuremix`。
分别选中同名场景音源和分组，点「添加所选音源」后开始回环。
BGM 是低频载波，Ambient 是低幅噪声，Voice 是回电提示音，SFX 是按键脉冲。
[预设](assets/Mix.azuremix)保存七条总线的参数，声部由场景提供。

调好推子后点「保存预设」。选中对应音源，点「应用到所选音源」并确认。
保存场景后，Player 从 `azure.audio-mix` 读取该组与主总线的合成参数。
界面、动画图、混音预设分别保存。撤销和重做按当前场景的编辑顺序执行。

## 发布与资源来源

停止运行并保存各面板。在「发布项目」选择工程和安装目录之外的新目录。
建议勾选「筛选公共示例」和「启动自检」，点「发布 Windows 游戏」。
核对回执和自检画面后，复制整个发布目录，双击以项目命名的 EXE。

模板仅依赖引擎自带的运行服务、字体和 `engine:/assets_public/narrative/gameplay.lua`。
[资源生成器](make_assets.py)使用 Python 标准库，固定随机种子生成几何和单声道 PCM。
在模板源码目录执行 `python -B make_assets.py` 会覆盖四个 glTF 和四个 WAV。
新建工程随附成品资产、配置与玩家指南。运行与发布均可直接使用这些资产。
