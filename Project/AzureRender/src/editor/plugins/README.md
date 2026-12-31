# 工程包管理与验收

在已打开的工程中选择 **工具 → 包管理器**。搜索中文名、英文名、插件 ID 或用途，点击 **启用** 或 **停用**。每个工程独立保存选择。缺少 `plugins` 或使用空数组的工程只打开基础工作区。

## 工程与插件契约

- 应用通过 [PluginTargets.cmake](../../plugins/PluginTargets.cmake) 装配提供者，在 [EditorPackages.hpp](../../plugins/EditorPackages.hpp) 登记名称、用途和版本。主仓与纯净版共用默认清单，初始内置包版本为 `1.0.0`。
- 规范 ID 为 `narrative`、`ui-editor`、`unity-import`、`animator-graph`、`audio-mixer`、`vfx-editor`、`material-graph`、`npr-study`。打开旧工程时识别 `unity_import`、`animator_graph`、`audio_mixer`，界面提示映射，下一次更改包时统一写回。
- `package.list` 返回已编入应用的包、依赖、启用状态与诊断。`package.set` 接受 `id` 和 `enabled`。启用时先开启依赖，停用时先关闭依赖它的包。系统先验证候选包，在下一帧复查未保存文档和磁盘清单。
- 检查通过后，系统写入工程文件并更新工作区。停用保留包配置和全部资产。
- 包切换会重建当前工程的插件实例。场景、标签和场景撤销历史保留，插件的临时预览及会话撤销历史会重置。请先保存插件文档。应用只挂载已编译的提供者。
- 编辑工具在 `install` 中用 `EditorPluginContext::registerDirtyDocument<T>` 注册 [IDirtyDocument](IDirtyDocument.hpp) 工厂。实例由标签按需创建。已有文档服务的 `bool dirty() const` 与 `void save()` 可直接适配。写入失败须抛出异常并保留修改。
- `document.dirty` 按标签统计场景和插件文档。`Ctrl+Shift+S` 与 `document.save-all` 保存全部已修改文档，`Ctrl+S` 保存当前场景。混音预设使用面板内的路径，初始为 `assets:/Mix.azuremix`。
- 切换工程或退出时可保存、放弃或取消。遇到冲突会停止保存，已完成的写入保留。
- 同时启用叙事和粒子编辑器后，在粒子面板顶部选择场景预览来源。`preview.modes` 列出可用模式，`preview.mode` 按插件 ID 切换。粒子播放、定位和单步可选中粒子模式。切到叙事后独立粒子时钟挂起，切回后继续。

## 2027-01-01 验收

验证环境为 Windows x64、MSVC Release 和 NVIDIA GeForce RTX 4060 Laptop GPU。
通过编辑器输入接口操作真实窗口并检查磁盘文件。结果限于本机，未做实体键鼠复核。

Release 回归通过 17 项，覆盖八个编辑器插件和宿主。未装配插件的应用另行验证启动与回退。纯净版预检覆盖八个默认提供者和六份工程清单。

[混音测试](../../../tests/plugins/audio_window.py) 同时使用三个旧 ID，均恢复为规范 ID 并提示迁移。
[导入测试](../../../tests/plugins/unity_window.py) 通过取消、重试和打开新工程，切换后旧工具已卸载。

| 项目 | 验证结果 |
| --- | --- |
| 答辩工程 | [工程清单](../../../projects/npr-study/project.azureproject) 启用 `npr-study`。当前 Release 打开原工程和演示副本，分别完成 19 和 213 个操作，演示副本采集 34 张截图。三镜头、六个阶段、暂停与复位、补光、轮廓和计时通过。固定预览为 1920 × 1080，三条渲染路径同姿态截图的视口像素哈希相同。 |
| 资产和入口 | `verify.py --local` 核验 138 个输入，操作前后 178 个资产的 SHA-256 一致，包含三个基线关卡。隔离副本使用原版 `OpenStudy.cmd`，默认演示和 `AZURE_STUDY_BASELINE=1` 各渲染 155 帧，分别可见 19 和 15 个研究控件。 |
| 热装卸 | [窗口用例](../../../tests/plugins/package_window.py) 从空清单开始，逐包启停，再全部启用并倒序停用。共点击 34 次，覆盖搜索和启用筛选。逐步核对工具菜单、10 个面板和 114 个不同的命令。命令数从 223 增到 337，再恢复为原有 223 项。重开工程仍为零启用。[依赖测试](../../../tests/EditorPluginTests.cpp) 验证缺失依赖、反向依赖和外部修改保护。无插件宿主拒绝不可用包后保留原工程。 |
| 紧凑窗口 | 在 1280 × 720 下分别使用 100%、150%、200% 缩放。三档均能搜索、启用和停用 `npr-study`。按钮和筛选控件均在窗口内。 |
| 文档 | [跨插件用例](../../../tests/plugins/EditorPackageIntegrationTests.cpp) 覆盖两标签、切工程与写入保护。实际快捷键使三个插件文档的未保存计数从 3 降到 0，关卡文件内容和修改时间均保持原值。取消切换或退出保留修改。按指定路径保存混音预设时原文件保持不变。保存冲突时保留外部文件与内存修改。 |
| 预览 | [窗口用例](../../../tests/plugins/package_documents_window.py) 同时启用叙事和粒子，浮动面板保留场景视口。切换时挂起或继续粒子时钟。[叙事工程](../../../tests/python/test_editor_plugins.py) 在切换后保留当前节点和粒子定位时间。切工程时移除旧命令。 |
| 隔离 | `check_module_boundaries.py` 检查源文件、链接和 Ninja 编译依赖。违规 0，`editorIsolation.pluginIncludes = 0`，`editorIsolation.pluginLinks = 0`。 |

早期回归中，其他标签曾遮挡包管理器。修复后逐包复测，窗口保持可操作。两项旧用例已按可选工具默认关闭的规则补验打开与布局恢复。
播放切换到场景后，混音器隐藏，实时电平测试曾超时。重新选择混音器标签后电平有读数，静音输出为零。

保留版首次编译图形管线超出单次调度预算，启用缓存检查点分批预热后复验通过。保留版演示和当前 Release 均提示未提供有效 HDR 环境图，沿用程序天空。
