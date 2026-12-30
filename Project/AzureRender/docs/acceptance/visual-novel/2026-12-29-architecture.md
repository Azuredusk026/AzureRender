# 叙事架构验收

使用 Windows MSVC Release，在[最小工程](../../../examples/narrative/README.md)中验证。
示例只用矩形、方块、按钮和短台词。使用独立工程副本，运行入口由项目和引擎挂载共同提供。
[作者操作](../../tutorials/narrative-project.md)给出加一张自定义交易图卡的完整步骤。

## 验收范围

| 对象 | 判断依据 | 复验记录 |
|---|---|---|
| 编辑器宿主 | 空目录程序启动，标准程序切换项目并回收面板、命令和诊断 | [项目插件](2026-12-29-plugins.md) |
| 项目指令 | 文件声明生效，图卡、端口、表单、时间键和历史一致 | [指令编辑](2026-12-29-commands.md) |
| 叙事与舞台 | 同一图和指令表产生两种舞台采样，预览与运行有独立状态 | [双舞台](2026-12-29-stages.md) |
| 同场景玩法 | 挂起、进度保存、结果分支、中断和恢复，场景版本不变 | [双向玩法](2026-12-29-gameplay.md) |

[结构化记录](2026-12-29-architecture-proof.json)包含任务号、原始 PNG 路径和摘要。
路径相对记录中的受管任务根目录。过程文件按[保留规则](../../development/artifact-retention.md)回收。
`groupState` 是整组退出状态，`exitCode` 是单个验证的返回值。
同组中一个用例失败时，其他已完成用例仍各自保留独立记录。

## 实机回放范围

最终对照组汇总 18 个用例，按每个进程使用的实际二进制、脚本和项目数据分别登记。
所选组及其中的用例都成功退出。共核对 102 份原始 PNG，对应 58 个不同的文件摘要。
插件关闭前后、撤销恢复、跨运行时输出等一致性检查会产生相同画面。

| 回放 | 调度记录 | 检查重点 |
|---|---|---|
| 空工厂宿主、项目切换、模板、项目交易 | #16684 | 插件释放、热重载、连线、属性表、版本冲突和运行分支 |
| 视口手势、从二维切到三维、混合图编辑 | #16667 | 多个矩形、调查区域、界面布局、未提交手势、撤销及重做 |
| 二维与三维编辑及播放、混合图播放 | #16675 | 同图的机位、变换、动作、预设与覆盖界面 |
| 从三维切到二维、三进程进度往返 | #16694 | 双向重载和同一槽位的读写摘要 |
| 单一运行时的游戏流程 | #16121、#16124 | Lua 与 CoreCLR 各自启动、购买、恢复、消费与反向信号 |
| 后端互换后的游戏流程 | #16645 | 同一 Player、相同托管程序集、六个检查点与十一对原帧 |

历史失败和修复经过见各项记录。原生测试检查接口和状态，独立回放检查用户操作与具体画面。
构建仅刷新依赖而未运行测试时单列为编译进度。

## 代码复核入口

表中列出各工作流的接口和关键实现。项目替换声明、处理器或舞台时，可分别验证影响范围。

| 工作流 | 接口与实现 | 提交定位 |
|---|---|---|
| 开关编辑能力 | [项目上下文](../../../src/editor/plugins/EditorPluginContext.hpp) → [装配与释放](../../../src/editor/plugins/EditorPlugins.cpp) → [叙事工厂](../../../src/plugins/narrative/NarrativePlugin.cpp) | `981e1148c`、`14dbf62db`、`023505302` |
| 验证项目依赖 | [边界入口](../../../tools/check_module_boundaries.py) → [实际编译依赖](../../../tools/cli/maintenance/editor_compiler_dependencies.py) | `f73121bcd` |
| 添加项目指令 | [声明](../../../examples/narrative/assets/commands.azluadata) → [注册表](../../../src/narrative/NarrativeCommandRegistry.hpp) → [表单映射](../../../src/plugins/narrative/panels/StoryCommandWidgets.cpp) | `e8e710c69`、`25629600f` |
| 修改时间键和连线 | [节点编辑](../../../src/plugins/narrative/authoring/StoryCommandEdits.cpp) → [时间轴](../../../src/plugins/narrative/panels/StoryTimelinePanel.cpp) → [文档事务](../../../src/plugins/narrative/authoring/StoryFileTransaction.cpp) | `7da9e7b45`、`db86c5b79`、`d8378bdcd` |
| 添加舞台与皮肤 | [执行器](../../../src/narrative/NarrativeExecutor.hpp) → [表现契约](../../../src/narrative/Stage.hpp) → [运行绑定](../../../src/plugins/narrative/runtime/PresentationBindings.hpp) | `53fa1926e`、`5e8e38611`、`c89d309b6` |
| 切换预览场景 | [文档投影](../../../src/plugins/narrative/document/StoryStage.hpp) → [场景预览](../../../src/plugins/narrative/preview/SceneStagePreview.cpp) → [分层预设](../../../src/plugins/narrative/stages/LayeredProgram.cpp) | `b7a32e6b4`、`d95fa2704`、`339fd6297` |
| 等待玩法结果 | [桥接](../../../src/narrative/GameplayBridge.cpp) → [按模块读写](../../../src/plugins/narrative/runtime/GameplayServices.cpp) → [进度恢复](../../../src/narrative/GameplaySnapshot.cpp) | `fa580eae5`、`3d6d2bb87`、`154f9e3eb` |
| 脚本发回事件 | [信号总线](../../../src/gameplay/contracts/SignalBus.hpp) → [Lua](../../../examples/narrative/assets/merchant.lua) 与 [C#](../../../examples/narrative/managed/Merchant.cs) → [跨语言复验](../../../tests/python/test_narrative_gameplay.py) | `794bb21d4`、`1360de2b0`、`f3210e6f6` |

## 复验条件

在引擎根目录使用受管调度。复用主 Release 目录，按当前目标增量构建。
先配置 CMake File API，然后构建 `AzureRender`、`AzureEditorBare` 和 `AzurePlayer`。
`$out` 指向新建的受管任务目录。`$ninja` 指向当前构建使用的 Ninja 可执行文件。
每个回放使用独立输出子目录。以下命令按核对目标分别运行。

```powershell
$bin = "build/ninja-msvc-release"
python -B tools/check_module_boundaries.py --source . --build-dir $bin --ninja $ninja --output "$out/edges.json"
python -B tests/python/test_editor_plugins.py --bare --executable "$bin/AzureEditorBare.exe" --output "$out/bare"
python -B tests/python/test_editor_plugins.py --executable "$bin/AzureRender.exe" --output "$out/switch"
python -B tests/python/test_editor_commands.py --from-template --executable "$bin/AzureRender.exe" --output "$out/nodes"
python -B tests/python/test_editor_gameplay.py --executable "$bin/AzureRender.exe" --output "$out/trade"
python -B tests/python/test_editor_overlays.py --executable "$bin/AzureRender.exe" --output "$out/overlays"
```

受影响的 CTest 集合由结构化记录的 `regression.passed` 列出。
复验前构建对应的 Release 测试程序并准备 Lua、CoreCLR 和 NativeAOT 运行环境。
用测试名筛选，编号随 CMake 配置变化。集合覆盖原视觉小说读写、脚本绑定、
模块边界、纯叙事执行、玩法服务、编辑操作和舞台适配。

```powershell
$report = Get-Content -Raw docs/acceptance/visual-novel/2026-12-29-architecture-proof.json | ConvertFrom-Json
$names = $report.regression.passed.PSObject.Properties.Name
$tests = ($names | ForEach-Object { [Regex]::Escape($_) }) -join "|"
ctest --test-dir $bin -C Release -j 1 --output-on-failure --no-tests=error -R "^($tests)$"
```

时间轴与舞台由同一验证入口驱动。二维、三维分别使用 `flat`、`space`。
编辑器传入 `--host editor` 和 `AzureRender.exe`。
独立 Player 传入 `--host player` 和 `AzurePlayer.exe`。
`--presets` 在副本中叠加旧版分层轨道，`--exchange` 在不同启动场景间复用进度。
`--tabs` 在同一编辑器进程切换两个场景标签，检查各自的游标与共享剧本的重载。

```powershell
python -B tests/python/test_narrative_stages.py --binary "$bin/AzureRender.exe" --host editor --mode space --output "$out/edit-space"
python -B tests/python/test_narrative_stages.py --binary "$bin/AzureRender.exe" --host editor --mode flat --presets --output "$out/edit-mixed"
python -B tests/python/test_narrative_stages.py --binary "$bin/AzureRender.exe" --host editor --mode flat --tabs --output "$out/tabs"
python -B tests/python/test_narrative_stages.py --binary "$bin/AzurePlayer.exe" --host player --mode flat --presets --output "$out/mixed"
python -B tests/python/test_narrative_stages.py --binary "$bin/AzurePlayer.exe" --host player --mode flat --exchange --output "$out/travel"
```

跨脚本复验使用 .NET 9 SDK 和与 Player 匹配的 CoreCLR 引擎绑定。
每个方向都从干净的存档根目录开始。末次启动使用另一套脚本绑定读取同一份中断快照。

```powershell
python -B tests/python/test_narrative_gameplay.py --binary "$bin/AzurePlayer.exe" --backend lua --resume-backend coreclr --output "$out/a"
python -B tests/python/test_narrative_gameplay.py --binary "$bin/AzurePlayer.exe" --backend coreclr --resume-backend lua --compare "$out/a/gameplay.json" --output "$out/b"
```

## 证据边界

插件工厂以 C++ 目标链接到选定的应用入口，项目开关控制实例的安装和释放。
新的项目指令可直接引用已注册的处理器。新增原生工厂时需构建对应目标。
编辑器验证使用生产命令、可见控件和窗口内输入回放。
独立 Player 验证从真实进程读取状态、存档和帧。
套件只覆盖文中列出的工作流。实体键鼠、第三方模块与跨平台发行需另行验收。

## 最终回归

#16702 审计了 48 个目标和 80,874 条包含关系，核对了 105 个 `AzureEditor` 编译单元。
核心编辑器引用插件头文件和链接插件的数量均为 0。
叙事文档引用具体舞台的数量为 0。完整结果见[编译边界](2026-12-29-plugins.md#最终编译边界)。

#16703 以单进程顺序执行受影响的 37 项 Release 测试，全部通过，用时 70.45 秒。
其中 `AzureEngine.VisualNovelLua` 和 `AzureEngine.LayeredPipelineLua` 检查原有视觉小说路径。
模板回放另在实际编辑器中验证旧剧本的编辑、撤销和存读档。
旧版阅读页、画廊、跨关卡交接及独立转场仍由原版导演处理。

本次受管目录共记录 186 个 Release 任务，在途峰值为 2，未投递 Debug。
156 个成功，25 个失败，5 个因预算停止。
失败数包含用于复现缺陷的反例。各项记录保留首轮表现和复验结果。
统计覆盖编译、定向检查和窗口回放，最终测试结果以 #16703 为准。
