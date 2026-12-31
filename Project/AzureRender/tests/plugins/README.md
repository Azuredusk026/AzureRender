# 编辑器插件验收

验收使用主 Release 构建。目标由[应用插件目录](../../src/plugins/PluginTargets.cmake)选择。
项目清单按需启用实例。关闭工程时释放面板、服务与操作。

## Unity 导入向导

[向导说明](../../src/plugins/unity_import/README.md)给出配置和操作步骤。
[窗口回放](unity_window.py)通过正式编辑器输入与观察接口执行。
使用原有 `Gallery` 和 `Mechanism`，仅补充着色器声明和画布文本夹具。

| 检查 | 验收结果 |
| --- | --- |
| 公共运行库 | 26 份脚本内容一致，照明切换模板单列。离线编译目录不含 Lua 文件。 |
| 编译器 | 调度 17752 通过全部 698 项 Python 用例，含 4 项向导用例。17724 通过 41 项 Lua 检查。 |
| Release 窗口 | 调度 17740 识别 4 个入口、3 份材质、3 份动画资产和 1 组 UI。 |
| 取消和重试 | 首次导入取消后无目标和暂存目录。原路径重试得到 1 个网格绑定，诊断为 0。 |
| 打开工程 | 生成工程 `Mechanism` 已打开。原面板和观察值随项目卸载。 |
| 安装布局 | 调度 17747 移动编译器组件与公共脚本后能扫描场景，装配摘要覆盖 27 份 Lua。 |
| 原生回归 | 调度 17742 与 17756 的 5 项 CTest 通过。覆盖迟到取消、同名竞争、异常和卸载。 |

首次调度 17730 因批处理解释器路径失败。修正启动命令后，17736 完成编译和链接。
共享头文件更新后，17745 和 17747 达到单次时限。17747 已完成重新链接与窗口复测。
17756 复核了 108 个编辑器目标文件，插件头依赖、链接和边界违规均为 0。
运行库的现行位置见[脚本说明](../../assets_public/importers/unity/runtime/README.md)。
[架构页](../../docs/architecture/unity-import.md)中 17 处旧脚本链接按相同文件名查阅该目录。

## 动画状态机图

[动画图说明](../../src/plugins/animator_graph/README.md)列出操作、格式与预览范围。
[原生测试](../animator_graph/AnimatorGraphTests.cpp)构建临时图。
[窗口回放](animator_window.py)打开合成 `Mechanism`，使用一根关节、两个片段和五个动画层。

| 检查 | 验收结果 |
| --- | --- |
| 节点与连线 | 窗口切换五层并把权重从 0.40 拖至 0.58。拖线连接 `lift` 与 `Signal/Return`，配置两个条件和 0.44 秒退出时间。 |
| 原生图 | 17786 的 5 项 CTest 通过。验证四类输入、Any State 展开与改向、入口、遮罩、层顺序和无效引用拒绝。 |
| 历史与写回 | 拖动合并，跨保存点撤销重做，保留事件、形变通道及扩展字段，外部改写时拒绝覆盖。 |
| 播放 | 17786 试播得到非零关节位移。Play 五层均进入 `lift`，两次目标采样权重从 1.67% 升至 5.00%。 |

首次构建 17770 达到单次时限。17772 在新宿主链接前启动，缺少新测试程序和插件。
17778 的测试辅助函数在 MSVC 上未通过默认参数编译，已调整初始化位置。
17780 和 17784 分次完成共享依赖构建。17786 完成链接与首轮窗口验收。
首轮连线后最右节点显示不全，播放时底图文字影响阅读。
调整构图与监视区后，17791 复测通过 5 项 CTest 和窗口回放。
末端节点两侧端口均可见。播放区同时显示五层读数、活跃节点和进度。
核对 108 个编辑器目标文件及两种宿主清单，插件头依赖、链接和边界违规均为 0。

## 音频混音器

[混音器说明](../../src/plugins/audio_mixer/README.md)列出总线、预设与设备边界。
[原生测试](../audio_mixer/AudioMixerTests.cpp)和[窗口回放](audio_window.py)使用临时 PCM16 波形。

| 检查 | 验收结果 |
| --- | --- |
| 波形 | 17809 正弦 Peak 为 0.25，RMS 为 0.176774。脉冲 Peak 为 0.5，RMS 为 0.032275。反相信号在 Master 抵消。 |
| 总线 | 17808 并发六个声部。BGM 增益从 1 拖至约 0.401，Ambient 保持原值。Mute 保留游标，Solo 切换后仅一路输出。 |
| 滤波与音高 | 17809 的 1 kHz 信号经低通和高通分别降至 0.0175、0.0037 RMS。验证 Master 联动和音高倍率对应的游标。 |
| 持久化 | 七条总线在新会话重载一致。拒绝越界值、独奏冲突、越界路径和并发覆盖。场景应用可撤销，重开后有原生包络。 |
| 设备 | 17809 在 Master 静音下开启实际设备，五秒后自动停止。17808 取消了确认框，Play 静音声部的原生包络非零。 |

初次调度将带测试的构建声明为纯编译，调度器拒绝启动。后续使用普通构建队列。
17804 和 17806 的首个滤波窗口包含预读样本，未达到稳定衰减值。
17809 分别核对切换窗口与后续窗口，稳定窗口沿用原衰减门槛。
物理扬声器听感、硬件回采与端到端延迟未经测量。

## 联合回归

17811 再次通过 698 项导入器用例。
17813 在同一个工程里加载三个插件及其面板，完成六声部窗口回放。
14 项 Release CTest 全部通过。范围包含导入、画布、动画图、编辑历史、工程切换和插件装配。
音频检查覆盖混音器、编解码、编辑工作流、设备关闭与通知队列。

调度 17815 通过 `check_module_boundaries.py` 的源码、链接及 Ninja 实际编译依赖检查。
检查覆盖 48 个目标与 `AzureEditor` 的 108 个编译目标文件。
`pluginIncludes` 和 `pluginLinks` 均为 0，`violations` 为空。
应用插件目录中的三个独立静态目标各自通过 `EditorPluginRegistry` 注册。
完整应用选择三个工厂，裸编辑器和 Player 均无对应链接。

同一轮构建完成全部 14 项 CTest 及三组窗口回放。
导入、动画图、混音器分别渲染 233、450 和 575 帧。
各窗口退出时缓冲区与图像计数均为 0。日志未发现 Vulkan 验证错误。
本专项在 Windows 主 Release 配置上验收完成。

三个插件可在工程顶层同时声明。

```json
{
  "plugins": ["unity_import", "animator_graph", "audio_mixer"]
}
```

保留原有工程字段和其他插件。重新打开工程时装配面板。

## 复核入口

使用主 Release 配置并启用 `BUILD_TESTING`。
按[应用插件目录](../../src/plugins/PluginTargets.cmake)中的默认清单配置编辑器目标。
重建 `AzureRender`、`AzureEditorBare`、`AzurePlayer` 和相关测试目标。
原生入口为 `AzureUnityImportTests`、`AzureAnimatorGraphTests` 和 `AzureAudioMixerTests`。

在引擎目录通过调度器运行下列命令，使用配置构建时的 Python 和 Ninja。
`$run` 指向已登记的任务目录。窗口脚本需要新的输出子目录。
输入来自编辑器回放接口。实体键鼠和原生文件选择对话框需另行复核。

```powershell
python -B -X utf8 -m unittest discover -s tests/importers/unity
python -B -X utf8 tests/importers/unity/check_runtime.py build/ninja-msvc-release/lua.dll
python -B -X utf8 tests/plugins/unity_window.py --output "$run/unity"
python -B -X utf8 tests/plugins/animator_window.py --output "$run/animator"
python -B -X utf8 tests/plugins/audio_window.py --output "$run/audio"
ctest --test-dir build/ninja-msvc-release -R "^AzureEditor[.](UnityImport|UnityWizard|UnityRuntime|AnimatorGraph|AudioMixer)$" --output-on-failure
python -B tools/check_module_boundaries.py --source . --build-dir build/ninja-msvc-release --ninja (Get-Command ninja.exe).Source --output "$run/boundaries.json"
```
