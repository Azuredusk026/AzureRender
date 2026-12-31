# AzureRender 纯净源码与 Studio 发行验收

> 文档类型：发行验收
> 验收日期：2026-12-31
> 来源：`main` 的 `18506e32fd6752fa65eedfcdfdc349602a3e6ce4`
> 适用范围：Windows x64、Ninja Release、Vulkan

## 交付物

以下路径相对引擎根目录。目录字节数按普通文件长度相加，包含清单本身。
目录的摘要取随附清单的 SHA-256，ZIP 与可执行文件的摘要直接对文件计算。

| 交付物 | 文件数 | 字节 | SHA-256 |
| --- | ---: | ---: | --- |
| `dist/AzureRender-Source-Clean.zip` | 2,591 | 31,026,150 | `1bd01ad4b566bef7b0e2a9df7bd80c9840dacab1fffca3d709bb7e3b298b1970` |
| `dist/AzureRender-Source-Clean/` | 2,591 | 46,893,708 | `e7c46aef87fd592f592e2164a36c761ce1c72e27ea491ee00b5a6c013bee238f` |
| `dist/AzureRender-Studio/` | 3,241 | 868,005,816 | `b58923113f5e27932cbc03c41d7600ef4c3534f3eb676763aea7538b5162269a` |
| `dist/AzureRender-Studio/bin/AzureRender.exe` | 1 | 18,880,512 | `ad29fd8edcd5dd7ff973f38e5464ff0d8cb6d789551834c6933721ca3c80d747` |
| `dist/AzureRender-Studio/bin/AzurePlayer.exe` | 1 | 11,760,128 | `fb5dfa5dd971c22aacac55e6e2f4f9769361b06b04753684665894147c169f58` |

源码从 `BUILD-CLEAN.md` 开始。Studio 双击 `Start-Studio.cmd`，从项目中心创建「夜航信标」。
命令行标记为 `0.1.0-rc1`，安装清单的引擎版本为 `0.1.0`。本次发行以提交与摘要定位。
[结构化记录](2026-12-31-clean-source-evidence.json)保留配置日志摘录、调度编号、逐项测试耗时、
模块边界、编译输入、窗口状态和五组 PSO 日志。[导出与交互审计](2026-12-31-engine-audit.md)给出范围和复现步骤。

## 来源与洁净性

先核对 `b949abcca` 的粒子编辑器、`00a93b1c7` 的材质节点图和 `3ec02952a`、`8088166bb` 的模板与回归。
[打包器](../../../tools/cli/release/package_source_review.py)按白名单读取 Git 对象。
五份未提交的历史文件保持原状。详见[原始摘要](2026-12-31-engine-audit.md#工作区保护)。

`MANIFEST.json` 对 2,590 个载荷文件逐个记录 SHA-256，共 46,466,701 字节。
两次导出的 ZIP 摘要一致。Windows `Expand-Archive` 将 ZIP 解压到带中文与空格的目录后再次通过检查。
源码目录在构建和运行前后均与冻结提交一致。另执行 66 个拒收用例、6 个整包改写检查和 9 个原审阅包回归。
用例包括修改源码、注入本地路径、夹带音频、替换模型、增加失效链接与改写清单。
仅核对清单可检出普通文件损坏，指定 `--revision` 还能检出源码和清单一起被改写的情况。

- 源码保留七个插件、四个 CC0 工作室环境、通用工程和生成示例。本地导入的游戏资产、历史工程、论文、构建缓存、声音文件与视频不随源码分发。
- 源码中的夜航信标保留交互、动画和混音预设。对白播放动作与音源同步移除。研究面板 ID、旧格式场景编号和调色预设名属于兼容接口。
- 黑洞示例的外部着色器来源条款尚未确定。源码包排除该示例的着色器和渲染器。`AzureRender.Pipeline` 验证显式选择可用管线、旧格式往返与拒绝未登记的工厂。
- 原 `render-only` 归档的许可说明曾链接至未打包的全景清单。按原有外部引用规则转为路径文字后，真实导出和按提交复验均通过。

```powershell
$rev = '18506e32fd6752fa65eedfcdfdc349602a3e6ce4'
$pkg = 'dist/AzureRender-Source-Clean'
python -B tools/package_source_review.py --profile clean-engine --revision $rev --verify $pkg
python -B tools/package_source_review.py --profile clean-engine --revision $rev --verify "$pkg.zip"
Get-FileHash -Algorithm SHA256 -LiteralPath "$pkg.zip"
```

## 独立构建

在 `dist/AzureRender-Source-Clean/` 内执行命令，`$b` 指向此前不存在的独立构建目录。
本次使用引擎根目录下的 `build/cr-065585/final-out`。下面的复现命令在临时位置另取新目录。
清空工作区工具搜索路径与开发资源覆盖，限制 Git 向上查找。
以 `vcpkg.json` 在 `$b/vcpkg_installed` 还原 56 个第三方包。
本机命中引擎仓库之外的 vcpkg 二进制缓存。未测无网络且没有第三方依赖的首装。

| 项目 | 环境 |
| --- | --- |
| 系统 | Windows 11 10.0.26200，13th Gen Intel(R) Core(TM) i9-13900HX，系统可见内存 31.7 GiB |
| 图形 | NVIDIA GeForce RTX 4060 Laptop GPU，驱动 595.79，Vulkan SDK 1.4.350.0 |
| 工具 | MSVC 19.44.35229.0，CMake 3.31.6，Ninja 1.12.1，Python 3.11.9 |
| 依赖 | vcpkg `d186940b2f0c4e8e5b4ff804af57d2a26fbfa091`，清单基线 `2bc124dac8436f5d8e108273aacf3f68d9824185` |

```powershell
$b = Join-Path ([IO.Path]::GetTempPath()) ('azure-' + [guid]::NewGuid().ToString('N').Substring(0,8))
$env:PYTHONDONTWRITEBYTECODE = '1'
.\tools\msvc_env.bat cmake --preset msvc-release -B $b -DBUILD_TESTING=ON -DVCPKG_MANIFEST_INSTALL=ON
.\tools\msvc_env.bat python -B tools/fix_msvc_deps_prefix.py $b
.\tools\msvc_env.bat cmake --build $b --parallel 6
$ninja = (Select-String '^CMAKE_MAKE_PROGRAM:[^=]+=' "$b\CMakeCache.txt").Line.Split('=',2)[1]
python -B tools/check_module_boundaries.py --source . --build-dir $b --ninja $ninja
$ctest = (Select-String '^CMAKE_CTEST_COMMAND:[^=]+=' "$b\CMakeCache.txt").Line.Split('=',2)[1]
& $ctest --test-dir $b -C Release -j 1 --no-tests=error --output-on-failure -R 'NullRhi|AzureEditor[.]|AzureNarrative[.]'
& $ctest --test-dir $b -C Release -j 1 --no-tests=error --output-on-failure
```

配置任务 `17926` 用时 35.282 秒。按 Ninja 依赖图分 9 批提交调度，最后用默认构建命令核对所有目标。
构建累计占用 772.515 秒，排队时间另计。编译生成编辑器、空工厂宿主、Player、着色器及测试。
核对 CMake 缓存、Ninja 规则、图、命令与 `ninja -t deps`。740 个对象涉及 2,020 个去重输入。
源包内 1,227 个，新建依赖目录 598 个，工具链 186 个，构建生成 9 个。清单外的仓库输入为 0。
逐目标读取 Ninja 的 `LINK_LIBRARIES`。编辑器链接七个工厂，空宿主未链接这些工厂。
Player 链接叙事运行时，未链接编辑器、ImGui 或七个编辑工厂。

| 检查 | 结果 |
| --- | --- |
| 模块边界 | 47 个目标，89,905 次包含检查。`violations=[]` |
| 编辑器隔离 | `editorIsolation.pluginIncludes=0`，`editorIsolation.pluginLinks=0`，API 头文件实现依赖为 0 |
| 核心 CTest | 19/19 通过，17.31 秒。覆盖两项 NullRhi、插件装卸、界面编辑器、叙事、Unity 导入、动画、混音、粒子与材质图 |
| 默认 Release 全量 | 90/90 通过，67.67 秒。其中 14 项标记为 `gpu` |
| Studio 扩展配置全量 | 97/97 通过，90.14 秒。其中 14 项标记为 `gpu` |

完整构建先使用源码默认选项。随后在同一独立目录打开 `AZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE` 与
`AZURE_ENABLE_SHADER_MODULE_PROTOTYPE`，使用 .NET SDK 9.0.319、NativeAOT 和 Slang。
重新生成并构建默认目标，复核边界和编译输入。扩展配置的两项编辑器隔离计数仍为 0。
配置时再次传入预设，CMake 提示已配置的工具链文件没有重新使用。缓存和编译输入确认依赖仍在独立目录。

### CoreCLR 版本核验

默认构建无需 .NET。扩展配置首轮在 `17953` 的四个 CoreCLR 用例中失败。
[绑定工程](../../../managed/EngineBindings/AzureEngineBindings.csproj)固定为 9.0.22，本机原有运行库为 9.0.21。
`17955` 核验 NuGet 包作者签名和仓库签名，再逐个比对 189 个文件。
只为子进程指定 `DOTNET_ROOT`，`17956` 单测和 `17957` 的四项回归均通过。`17958` 对完整配置复验。
Studio 的两个启动器使用随附运行库。自行构建时，编译工具与运行库须分别就绪。

从源码根目录复现扩展配置时，在默认配置后执行以下命令。
下例假定所选的 .NET SDK 目录内也提供 9.0.22 运行时。分开安装时分别指定运行库根目录和 `dotnet.exe`。

```powershell
$dotnet = (Get-Command dotnet.exe).Source
$env:DOTNET_ROOT = Split-Path -Parent $dotnet
$slang = Join-Path $env:VULKAN_SDK 'Bin\slangc.exe'
.\tools\msvc_env.bat cmake -S . -B $b -DAZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE=ON -DAZURE_ENABLE_SHADER_MODULE_PROTOTYPE=ON "-DAZURE_DOTNET_EXECUTABLE=$dotnet" "-DAZURE_SLANG_COMPILER=$slang"
.\tools\msvc_env.bat python -B tools/fix_msvc_deps_prefix.py $b
.\tools\msvc_env.bat cmake --build $b --target AzureManagedDevelopmentCompiler AzureShaderModulePrototypes AzureManagedArtifacts
.\tools\msvc_env.bat cmake --build $b --parallel 6
& $ctest --test-dir $b -C Release -j 1 --no-tests=error --output-on-failure
```

## Studio 安装与窗口

从上述扩展构建执行 `cmake --install`。按冻结提交补齐项目中心登记的四个模板和公共素材。
`studio-build.json` 标明工厂宿主、模板与依赖版本。`install_manifest.json` 收录 3,240 个载荷文件。
安装、模板发布与目录迁移后均使用[安装校验器](../../../tools/cli/release/verify_install_manifest.cmake)复核。
编辑器和 Player 在仅有系统目录的 PATH 下通过版本与资源检查。
两份 Slang 编译报告的输入路径分别以源码根目录和 Vulkan SDK 为基准。
逐项核验源文件、编译器和 SPIR-V 摘要后更新报告指纹，重建安装清单。
清单比较只有两份报告发生变化。按最终清单重跑模板编辑、发布、复验与两个 Player 进程。

安装校验核对 21 项许可。另按运行库和 Python 依赖包保留许可与来源。
在系统工具搜索路径下，分别用安装目录的 CoreCLR 和 NativeAOT 执行 12 帧回放。
两个进程各载入一个脚本，角色位置均为 `[4, 5, 6]`，脚本和呈现错误均为 0。
再从 `Start-Studio.cmd` 打开路径含空格的 CoreCLR 工程，依次播放、暂停和停止。
运行 9 步后恢复编辑状态，三项操作全部通过。

在引擎根目录执行以下只读核验。若已移动安装目录，只需调整第一行。

```powershell
$ErrorActionPreference = 'Stop'
$studio = (Resolve-Path 'dist/AzureRender-Studio').Path
$index = Join-Path $studio 'install_manifest.json'
if ((Get-FileHash -LiteralPath $index -Algorithm SHA256).Hash -ne 'b58923113f5e27932cbc03c41d7600ef4c3534f3eb676763aea7538b5162269a') { throw '清单摘要不符' }
$manifest = Get-Content -LiteralPath $index -Raw -Encoding UTF8 | ConvertFrom-Json
if ((Get-ChildItem -LiteralPath $studio -File -Force -Recurse).Count -ne ($manifest.file_count + 1)) { throw '文件数不符' }
foreach ($f in $manifest.files) {
    $file = Join-Path $studio $f.path
    if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $f.sha256) { throw $f.path }
}
"核对通过，共 $($manifest.file_count) 个载荷文件。"
```

在夜航信标副本的四项配置上追加导入、粒子与材质工具，以默认停靠布局打开原生窗口菜单。
实测九个插件面板为 `story-writing`、`ui-hierarchy`、`ui-palette`、`ui-inspector`、`unity-import`、
`animator-graph`、`audio-mixer`、`vfx-editor` 和 `material-graph`。
结构化记录的 `editor.windowCapture` 保存启用项、菜单列表和原始截图摘要。
受管截图 `2026-12-31-studio-window.png` 的 SHA-256 为
`6c6e6c77a4f689d4a808a5cf48547a33b863bb3a6351a7a092a22e6b51428bd2`。

| 范围 | 实测 |
| --- | --- |
| 装配 | 七插件共同加载，打开 9 个插件面板。工作区返回 28 个面板，窗口菜单有 27 个面板项。323 条编辑命令名称互异，卸载移除 102 条，重新装入后集合一致 |
| 组合 | 每批交替打开两个临时副本，覆盖 `2⁷ = 128` 个插件集合。用未启用插件时的登记集合与七个单插件的增量推算各组合，逐一对照实际面板和命令。实测登记集合逐项一致，未发现重复、缺失或卸载残留，界面错误为 0 |
| 快捷键 | Windows 窗口消息验证 W、E、R、Q、F。`Ctrl+K` 搜索中英文命令和混音面板。默认组合没有发现抢占 |
| 叙事与界面 | 剧本 7 个节点均可达，警告和错误为 0。单独启用叙事增加 37 条命令和 1 个面板。验证界面层级、布局、输入和缩放。空宿主拒绝缺失工厂后保留原文档 |
| 导入、动画与音频 | 随附 Python、PyYAML、NumPy 和 Pillow。Unity 向导扫描公开合成夹具并编译 14 个文件。动画、音频面板分别回放编辑与试听 |
| 粒子 | 独立预览按 1/60 秒步进并定位到 0.65 秒。暂停时画面保持，单步后 18,132 个像素变化。发射器、寿命曲线、保存和重新装配均通过 |
| 材质与视口 | 体积边界拖动 44 像素，实测视图顺序为 `target → base → layer`。拒绝环路与类型不匹配后画面没有像素漂移。PBR 与 StylizedToon 动态预览在暂停时保持，重启后恢复运动 |
| 模板 | 夜航信标的 26 个文件与来源一致。一个编辑会话修改 5 份资产，连续撤销 6 次再重做 6 次。发布并校验 1,225 个文件，合计 457,190,187 字节。两个 Player 进程核对 4 个检查点。另对 5 个工程回放，4 个与源码共有的工程逐一比对第 4 帧，图像摘要一致 |

Studio 包含 961 个 SPIR-V 文件和 18 个 CC0 工作室环境。常规材质运行使用烘焙贴图。
启动动态预览需本机 Vulkan SDK 的 `glslc`。将启用 `material-graph` 的工程副本中的 `project.azureproject` 拖到 `Start-Material-Preview.cmd`。
启动器使用随包网格着色器和 128 个匹配的变体，在工程目录中生成预览配置。
普通编辑器启动与独立 Player 无需着色器编译器。

直接启动 `Start-Material-Preview.cmd` 时，缺失 SDK、未启用插件或选择安装目录内的模板都会收到明确提示。
在带中文和空格的工程副本上，首轮任务 `18003` 的控制台断言失败。
编辑器将结果写入自身的 `azurerender.log.jsonl`。该文件记录 63 帧、缓存保存成功与卸载后资源归零。
`18004` 使用新副本，核对编辑器进程、工程和热重载参数，按原生窗口消息正常关闭。
复测共渲染 173 帧，缓冲区和图像均释放。夜航信标缺省使用程序天空，日志保留环境回退提示。
`18005` 再次校验完整安装树，所有文件与测试前一致。

## PSO 缓存对照

每组使用两个内容相同的「夜航信标」副本，额外启用导入、粒子和材质图。
每次启动新进程，使用空白编辑器偏好。第一次无应用缓存，正常退出后只向第二个副本复制 Vulkan `.azpc`，复制前后核对文件摘要。
计时从启动进程前开始，到验证端点就绪、推进六帧并收到工作区响应为止。使用 1920 × 1080 隐藏原生窗口与固定步长。
操作系统页缓存与驱动缓存保持原状。

| 组 | 空缓存 ms | 读缓存 ms | 空减热 ms | 载入字节 | 空缓存命中 | 读缓存命中 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 1869.396 | 1887.510 | -18.114 | 7,931,672 | 32/76 | 76/76 |
| 2 | 1856.306 | 1741.456 | 114.850 | 7,931,672 | 33/76 | 76/76 |
| 3 | 1995.230 | 1796.556 | 198.674 | 7,931,672 | 33/76 | 76/76 |
| 4 | 1949.971 | 1777.404 | 172.567 | 7,931,672 | 34/76 | 76/76 |
| 5 | 2051.043 | 1686.904 | 364.139 | 7,931,672 | 32/76 | 76/76 |

空缓存中位数为 **1949.971 ms**，读缓存中位数为 **1777.404 ms**。读缓存的启动时间中位数下降 8.85%。
四组读缓存较快，第一组慢 18.114 ms。
五组逐对差值的中位数为 172.567 ms。每组核对 `empty → stored → loaded`、设备配置标识、写入与载入字节数。
命中数来自 Vulkan 管线创建反馈。计时包含窗口、资源和插件初始化，不能单独归因于 PSO。

## 使用边界

- 工厂随宿主静态编译，项目清单决定启用项。夜航信标默认使用叙事、界面、动画与混音，保留了原工程配置。
- 叙事和粒子共用一个场景预览服务。启用粒子的 64 种组合中，32 种由叙事提供预览，另 32 种可用独立粒子时钟。需要独立粒子时钟时，在工程副本中关闭叙事工具。
- 已复现重置自定义键位产生重复 W 的情况。先释放该默认键再重置。普通工程会隐藏研究面板，自动脚本应回读可见性。
- `Ctrl+S` 保存场景，界面、动画与混音分别保存。窗口采用平铺菜单，建议用 `Ctrl+K` 定位。历史菜单名称与实际入口见[交互审计](2026-12-31-engine-audit.md#需要留意的交互)。
- 本机窗口测试使用原生窗口消息与验证端点，未测其他电脑、显卡、手动键鼠体验或显示器首帧延迟。
- 本次验收结束时，自动审批拦截了隔离构建目录的递归清理。`build/cr-065585/` 保留预检、SDK 探针和最终构建，共 22,001 个文件，逻辑大小 9.52 GiB。两份交付物均排除该目录。

## 文档核验

六份定稿文档通过 `check_doc_style.py`。核对 562 个本地链接，其中 120 个带标题锚点，均可定位。
源码包的 11 份说明包含 192 个本地链接。Studio 的 8 份说明包含 7 个本地链接。
两组检查均含标题锚点，未发现失效链接。Python 与第三方许可目录另按来源清单核验。

`audit_repository.py` 的 5 项忽略规则探针通过。活动文档有 78 处断链，仓库另有 33 个已跟踪的本机工具状态文件。
对 `docs/` 下 1,732 篇 Markdown 逐篇复核，18 篇中有 633 处断链，81 篇中有 473 处文风问题。
这些结果与[文档基线](2026-12-31-engine-audit.md#文档基线)的失效项分布相符，均在本次定稿文件之外。
全站 MkDocs 严格构建仍报告 22 个警告。完整站点的审计结果保留为未通过。
