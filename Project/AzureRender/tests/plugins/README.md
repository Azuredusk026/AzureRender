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

## 复核入口

从引擎目录通过调度器运行以下命令。窗口脚本的输出路径应指向受管任务内的新目录。
输入来自编辑器回放接口。实体键鼠和原生文件选择对话框需另行复核。

```powershell
python -B -X utf8 -m unittest discover -s tests/importers/unity
python -B -X utf8 tests/importers/unity/check_runtime.py build/ninja-msvc-release/lua.dll
python -B -X utf8 tests/plugins/unity_window.py --output "$run/unity"
python -B -X utf8 tests/plugins/animator_window.py --output "$run/animator"
```
