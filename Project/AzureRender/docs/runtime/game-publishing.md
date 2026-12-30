# Windows 游戏项目与发布

> 文档类型：使用说明
> 适用范围：Windows x64、Release、项目 Schema v1
> 更新日期：2026-12-28

## 创建与编辑

双击 `bin/AzureRender.exe` 进入项目中心。
中心支持新建项目、打开文档和最近项目。
完整 GUI 步骤见[项目中心指南](../tutorials/project-center.md)。

游戏模板包含两个关卡、角色控制脚本、触发器、动画、界面和音效。项目使用公开资产，按挂载路径访问文件。每次创建生成独立项目标识和资产侧车。

```powershell
& "<引擎安装目录>/bin/AzurePlayer.exe" --create-game "D:/Games/MyGame"
& "<引擎安装目录>/bin/AzureRender.exe" --editor-project "D:/Games/MyGame/project.azureproject"
```

AzureRender 同样提供 `--create-game <空目录>`。项目中心提供模板创建入口。新目录必须为空，创建失败时清理候选目录。

模板角色通过 WASD 移动，空格跳跃，进入传送区域后切换关卡。界面 Pause 按钮控制暂停，P 恢复运行，O 在暂停时单步推进。动画由角色运动状态驱动，传送和目标关卡触发音效。

## 准备引擎安装树

发布使用 Release x64 安装树内的工具与 Python。
安装树包含编辑器、Player、游戏入口和依赖 DLL。
着色器、公开资源、字体和第三方许可随包分发。
独立游戏的运行依赖为 Windows 与 Vulkan 驱动。

```powershell
cmake --build "<Release 构建目录>"
cmake --install "<Release 构建目录>" --config Release --prefix "D:/AzureEngine"
```

`share/AzureRender/runtime-build.json` 记录引擎版本、实际构建配置、平台和架构。构建工具检查该记录，并要求 Release x64。完整发布门禁见 [开发与发布](../development-and-release.md)。

## 分发声明

安装阶段将渲染、字体、动画和其他依赖的声明放入 `share/AzureRender/licenses`。
[安装规则](../../cmake/AzureNotices.cmake)从同一来源取得文件内容和 SHA-256。
`runtime-build.json` 中的 `noticeDigests` 用相对路径索引这些文件。
完整列表由当前构建的依赖和脚本后端决定。

[打包工具](../../tools/cli/release/build_game.py)先核对安装目录，再校验生成的游戏包。
声明缺失或内容不同会阻止打包。请使用相同配置重新安装，保留原始声明。
已有安装缺少该字段时，仍按原有必备许可清单复核。
游戏资源的来源授权和项目代码的发布许可另行确认。

## 构建游戏

保存其他打开的关卡，结束编辑器内的运行预览。
从工具栏打开「发布项目」。安装版编辑器自动填写引擎目录。
为游戏选择独立的输出目录，按需勾选「便携 ZIP」和「启动自检」。
点击「发布 Windows 游戏」，编辑器保存当前关卡并启动后台任务。

进度条的每格对应一项工作。悬停可查看步骤名称，高亮格表示当前阶段。
点「取消任务」后，等待当前检查完成并清理候选文件。
提交阶段需要等待文件替换结束。关闭编辑器时，先等待发布任务结束。

成功回执包含入口程序、文件数、体积、清单摘要和本次发布目标。
自检成功后，面板显示独立游戏的末帧。悬停可放大，点击「定位自检截图」可查看原图。
「定位 ZIP」打开归档所在目录。修改输入框只改变下一次的发布配置。
「覆盖已有发布包」只对一次任务生效。切换工程时清空旧回执与输出目录。

| 操作 | 运行行为 |
| --- | --- |
| 复核文件 | 从回执定位目录并核对清单、文件和可选 ZIP。复核失败时，修复文件后可以重试 |
| 试玩发行包 | 启动前重新校验，并把本次摘要与发布回执逐项比对。验证通过后运行回执指定的入口 |
| 结束试玩 | 请求本次试玩的游戏窗口正常关闭。直接关闭游戏窗口也会结束试玩 |

试玩存档根目录为项目下的 `.azure/playtest`。正式运行沿用玩家存档位置。
自检和试玩均启动随包程序。自检画面属于本次发布记录，文件复核以发行清单为准。
SHA-256 用于检查一致性。安装树和工程须来自可信来源。

构建时按[项目挂载规则](engine-foundation.md)选择资源。工程声明的 `localPath` 存在时，构建工具将该目录的完整内容复制到 `game/<挂载名>/`，并从成品工程中移除本机路径。本机目录的同级文件与缓存留在源工程。

探索关、Sky Steps 和庭院要求本机导入目录完整。打包前先打开工程核对角色，再按项目资源的授权范围使用游戏包。本机测试包里的主角位于 `game/assets/manny.glb`。

使用 [Manny 示例](../../projects/Core3CShowcase/README.md)时，独立游戏目录包含本机导入的模型和动画。作品集只发布录屏和截图。

面板提供输出目录和日志入口。
最近一次任务的日志保存在项目 `.azure/game-build.log`。
启动器日志保存在发行目录的 `captures/game-startup.log`。
缺少构建工具或 Python 时，任务返回错误。
任务结束后恢复场景编辑。

构建期间锁定场景编辑。目标目录与项目和引擎输入目录分离。
选择新路径、空目录或同一项目的完整发行目录。已有发行目录需要明确选择覆盖。

终端可直接使用安装树自带的 Python 和发布工具。

```powershell
& "D:/AzureEngine/share/AzureRender/tools/python/python.exe" `
  "D:/AzureEngine/share/AzureRender/tools/build_game.py" `
  --project "D:/Games/MyGame/project.azureproject" `
  --install "D:/AzureEngine" --output "D:/Delivery/MyGame" `
  --archive --test-launch
```

### 筛选公共示例

默认发布完整公共资源。需要减少随包示例时，在发布面板勾选「筛选公共示例」。
「指定保留」列出安装树 `assets_public` 下含 `project.azureproject` 的独立目录。
内嵌工程跟随最外层工程一起发布。工程挂载、公共脚本、字体、着色器和许可照常随包复制。

[筛选模块](../../tools/cli/release/game_public_assets.py)从候选工程的实际挂载、公共共享文件与指定保留目录开始，
沿 `engine:/assets_public/目录/文件` 或 `assets_public/目录/文件` 形式的字面路径追踪直接和间接引用。
读取时兼容 Windows 分隔符和 JSON 转义。文本中出现路径也可能使对应示例保留。
脚本拼接、外部数据、目录别名和跨目录相对引用需要作者在「指定保留」中勾选相应目录。
启用筛选时，发布工具扫描工程和保留示例内的全部关卡及场景。
工具按 `worldEnvironment.studioLight` 收集[工作室环境](environment-assets.md)。
游戏包保留引用的原图、预览和对应清单项。未使用环境时省略世界图库。
脚本直接引用世界图库路径或 `studioLight` 时保留全库。
编号无效或选中资源缺失会中止发布，原安装目录保持原状。

依赖范围不确定时使用完整公共资源。发布后在独立环境中回放相应路径。

命令行可追加 `--filter-examples`。每个手动保留目录使用一个 `--keep-example`，
例如 `--filter-examples --keep-example scene_inspector --keep-example third_person/game`。
名称相对 `assets_public`，使用安装树原始大小写和正斜杠。重复目录、未知目录或越界路径会使发布失败。
自动化命令 `project.build` 对应布尔字段 `filterExamples` 和字符串数组 `keepExamples`。

启用筛选后，`game_manifest.json` 和成功回执都包含 `publicExamples`。
`pinned`、`referenced` 和 `omitted` 分别列出指定保留、引用保留和省略的工程。
`omittedFiles` 与 `omittedBytes` 按源安装树中可发布的文件计数，体积为压缩前字节数。
独立复核从成品重新追踪引用，核对工程描述和文件范围。省略文件的原始体积需要源安装树才能重算。

## 发行事务

[发布工具](../../tools/cli/release/build_game.py)在目标旁建立候选目录。
先复制选中的挂载和项目配置，再让安装版 Player 校验该副本。
资源导入产生的侧车保留在副本内。清除临时缓存后，随包 Player 重新校验。
运行时、着色器、字体和许可与项目内容共同登记在清单中。

[交付模块](../../tools/cli/release/game_delivery.py)负责启动自检、压缩包、进度通知和目标替换。

| 选项 | 行为 |
| --- | --- |
| `--archive` | 在同级目录写入 `MyGame.zip`。压缩包内只有一个顶层目录、清单和清单列出的文件 |
| `--test-launch` | 从独立工作目录启动候选包的原生入口，使用临时存档和精简的系统搜索路径 |
| `--replace` | 核对旧版项目标识和文件。已有对应 ZIP 时需要同时选择 `--archive` |
| `--events` | 每个阶段开始时输出带有 `[publish]` 前缀的版本化 JSON 记录 |
| `--cancel-file <文件>` | 指定本次任务的取消标记。提交前发现标记时返回退出码 2 |

启动自检需要可用的 Windows 桌面与 Vulkan 驱动。
检查脚本和表现层诊断，读取连续四帧，保存末帧到 `captures/publish-preview.png`。
自检截图、运行日志、缓存和存档不进入 ZIP。

ZIP 按清单写入。复核逐项检查唯一路径、字节数与解压后的 SHA-256。
提交前检查目标身份、目录项、大小和修改时间。替换时先备份旧目录和旧 ZIP。
任一候选重命名失败时，恢复已移动的旧目标。
提交开始后等本次目录事务结束。

Windows 目录提交遇到共享冲突时，每次重命名最多重试两秒。
该规则适用于备份、提交和恢复。

每次 Player 项目校验的默认预算为 1800 秒。
`--validation-timeout` 设置每次校验的秒数预算。
合法值为大于零且至多 3600 的有限数值。
安装版与随包 Player 使用相同的单次检查预算。

```powershell
& "D:/AzureEngine/share/AzureRender/tools/python/python.exe" `
  "D:/AzureEngine/share/AzureRender/tools/build_game.py" `
  --project "D:/Games/MyGame/project.azureproject" `
  --install "D:/AzureEngine" --output "D:/Delivery/MyGame" `
  --validation-timeout 1800
```

超时返回失败，候选目录按目录事务清理。
已发布包按现有回滚规则保留。
预算属于离线资源检查，运行性能按所属门禁验收。

## 包结构与运行

| 路径 | 内容 |
| --- | --- |
| `<项目名称>.exe` | 原生游戏入口，读取包内启动描述 |
| `AzureGameLauncher.exe` | 命令脚本使用的固定名称原生入口 |
| `game-launch.json` | 包内项目、Player 与运行参数 |
| `start-game.cmd` | 转交参数给固定名称原生入口 |
| `bin/` | Player 和 Release DLL |
| `game/project.azureproject` | 独立项目配置 |
| `game/<挂载名>/` | 关卡、脚本、模型、侧车及其他项目资源 |
| `share/AzureRender/` | 着色器、公开资源、字体、许可证与构建元数据 |
| `game_manifest.json` | 项目标识、启动入口、版本与文件大小和 SHA-256 |
| `GAME-GUIDE.md` | 项目提供的操作与任务说明 |
| `QUALITY.json` | 项目提供的质量配置与启动分辨率 |

分发整个游戏目录，双击项目命名的 exe 运行。
Monica 项目的入口为 `Monica.exe`。
入口依据自身位置加载包内 Runtime 与项目。
目录支持移动，以及中文和空格路径。

命名入口和命令脚本共用启动描述及档案规则。
命令脚本以 ASCII 保存，并转交全部调用参数。
清单的 `launcher` 字段登记固定名称入口。
项目名称与固定入口相同时，共用同一文件。

运行时在可写目录生成缓存和诊断记录。
启动失败的日志为 `captures/game-startup.log`。

```powershell
& "D:/AzureEngine/share/AzureRender/tools/python/python.exe" `
  "D:/AzureEngine/share/AzureRender/tools/build_game.py" --verify "D:/Delivery/MyGame" --archive
```

仅检查目录时省略 `--archive`。最后一行 JSON 提供入口、项目标识、文件数、总字节数和清单摘要。
选用 ZIP 时还包括 ZIP 字节数和摘要。目标已有包时，按清单保留既有结果直至新包检查通过。

清单验证检查不可变文件，并允许 `game/.azure/` 缓存和 `captures/` 诊断输出。
发布复制规则排除缓存、临时文件和版本控制目录。私有资产、捕获与作品集目录触发发布边界错误。
游戏包包含原生入口、Player 及其运行依赖。

项目根目录可提供 `GAME-GUIDE.md` 与 `QUALITY.json`。构建复制这两份普通文件，并登记 SHA-256。质量说明的 `width` 与 `height` 为 1 至 8192 的整数。启动脚本使用该分辨率，命令行参数可覆盖它。

探索项目的操作说明包含移动、相机、交互、任务和重开。质量说明包含四级 2048 阴影、完整材质与目标帧率。公开标准项目使用 100 实体、四角色与八灯。

## 原生入口的档案

原生游戏入口为 Player 选择持久档案根目录。
根目录按以下优先级确定。
项目存档再按项目身份隔离槽与媒体副本。
包的目录移动保持档案身份。

1. 启动参数 `--save-root` 指定的目录。
2. 环境变量 `AZURERENDER_SAVE_ROOT` 指定的绝对目录。
3. Windows 本地应用数据目录下的 `AzureRender/GameSaves`。

环境变量为空时使用系统默认目录。
相对环境路径在启动 Player 前返回失败。
默认目录查询与只读启动保持存档目录原状。
首次业务写入由项目存档服务创建所属目录。

本机开发和自动回放显式指定 D 盘任务档案。
发布入口接受中文、空格及显式目录覆盖。
直接启动 `AzurePlayer.exe` 时，通过 `--save-root` 选择持久档案。
契约与版本见[项目存档](project-save-store.md)。

```powershell
$env:AZURERENDER_SAVE_ROOT = "D:/Games/Profiles"
& "D:/Delivery/MyGame/MyGame.exe"
& "D:/Delivery/MyGame/MyGame.exe" --save-root "D:/Games/AlternativeProfile"
```

[原生档案证据](../acceptance/npr-room/platform-scenarios.md#原生启动器项目档案)记录真实入口与恢复结果。

## 验收与能力边界

引擎安装树提供 `tools/ai_bridge.py` 与 `tools/ai/`。
编辑器按配置启用 Python 模型服务。
Python 路径和凭据由部署环境提供。
独立 Player 使用其运行模块装配。

内容提案经制作流程应用后成为项目资产。
生成资产的来源元数据进入发布核验。
模型配置的具体接入见[内容提案](content-proposals.md)。

`AzureEngine.GamePackageRules` 覆盖目录事务、哈希、配置与发布边界。Release 的 `AzureEngine.GamePackage` 从实际编辑器构建包，移动目录并移走输入。它在隔离 PATH 下运行角色、切关、声音、界面和动画，并检查退出释放。

`AzureEngine.PlayablePackage` 验证完整探索关卡。实际编辑器构建包后，测试移动目录并移走自建输入。隔离 PATH 下完成全部任务与两次重开。随后执行 20 次切关和 20 次重开，核验驻留与退出释放。

长跑使用包内 Player 与真实时钟。工具正常关闭自有进程窗口，并检查完整运行时间。运行期间只执行一个 GPU 验收任务，源码保持固定。

```powershell
python tests/python/test_playable_package.py `
  --build-dir build/ninja-msvc-release `
  --editor build/ninja-msvc-release/AzureRender.exe `
  --output "build/delivery/Azure Exploration" `
  --evidence build/delivery/package-evidence

python tools/run_playable_long_run.py `
  --package "build/delivery/Azure Exploration" `
  --output build/delivery/long-run --seconds 1800
```

长跑覆盖最小化、恢复、960×540 与 1920×1080 切换。预热 120 秒后比较稳定资源和工作集。全部 GPU CSV、周期资源记录与每分钟窗口进入报告。CPU 详细样本保存最后 8192 帧。

常规 CPU 百分位使用每 240 帧的固定间隔记录。切关额外记录按提交门禁单独检查。主线程额外耗时 P99 至多为 8 ms，提交帧 P99 至多为 33.3 ms。GPU 百分位使用全部有效帧和每分钟窗口。

原始采样与分析分别记录源码指纹。复核使用 `--reanalyse --provenance <构建关联清单>`。工具核验运行时源码、Player 和游戏包哈希。原始数据保持完整，复核报告记录其 SHA-256。

短时探针使用 `--probe --seconds 60`，结果登记为探针。正式验收要求连续运行至少 1800 秒。完整预算与结果见[可玩关卡性能与加载](playable-performance.md)和 [P1 验收](../acceptance/p1/2026-10-05.md)。

探索发布包的后继平台使用实时路线长跑。
工具为 `tools/run_platformer_long_run.py`。
它核验跳跃、承载、金币、恢复与重复通关。
命令和覆盖见[平台长跑入口](../acceptance/p5/closure/platformer-long-run.md)。

游戏表现遵循 [项目编辑与游戏界面](editor-game-ui.md)的动画和界面能力边界。模板使用公开测试模型展示玩法链路。Android 状态为 Deferred。

发布工具由项目自行实现，复用 AssetDatabase、Level、安装许可和 Player。Python 标准库承担文件复制、进程调用和 SHA-256 计算。

## Windows 资源路径

安装和发布使用文件系统原生路径定位资源。
运行时内部使用 UTF-8 字符串传递资源路径。
着色器读取和文件名识别均按 UTF-8 解码。
移动发布目录后，启动器从包内定位 Player、项目及着色器。

公开方块检查编辑器和 Player 的中文与表情符号路径。
《观测桌》1.0.0 检查中文和普通目录的两个启动入口。
验收覆盖旧档加载、着色器初始化与退出资源释放。

[主线路径验收收据](../acceptance/nr/evidence/2026-11-28/shader-utf8-mainline.json)
