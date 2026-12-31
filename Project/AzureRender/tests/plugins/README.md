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

## 复核入口

从引擎目录通过调度器运行以下命令。窗口脚本的输出路径应指向受管任务内的新目录。
输入来自编辑器回放接口。实体键鼠和原生文件选择对话框需另行复核。

```powershell
python -B -X utf8 -m unittest discover -s tests/importers/unity
python -B -X utf8 tests/importers/unity/check_runtime.py build/ninja-msvc-release/lua.dll
python -B -X utf8 tests/plugins/unity_window.py --output "$run/unity"
```
