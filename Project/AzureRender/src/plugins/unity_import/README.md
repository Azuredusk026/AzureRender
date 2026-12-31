# Unity 导入向导

在工程的 `.azureproject` 顶层加入 `"plugins": ["unity_import"]`。
已有插件时，把标识符追加到原数组。重新打开工程后选择 **Unity Import**。
面板关闭后可在视图菜单中重新打开。

## 使用流程

1. 选择含 `Assets/` 的目录，或输入绝对路径并点击“扫描工程”。
   扫描支持只包含一个 Unity 工程的父目录。
2. 查看场景与预制体、材质、动画及界面清单。点选一个入口后进入下一步。
   清单覆盖工程内的候选文件，实际依赖以导入清单为准。
3. 选择已有父目录，填写新的工程目录名。目标须位于来源之外。
   可开启严格诊断、保留材质属性和 1 至 6 个片段工作进程。
   材质画像与运行期配置沿用[编译器选项](../../../tools/importers/unity/README.md)。
4. 导入期间查看编译阶段、诊断和进度。取消后可以用原路径重试。
   成功时点击“打开生成的工程”，由编辑器执行 `project.open`。

场景和 UI 根据文本序列化头识别。材质沿父级读取 ShaderLab 声明。
仅有通用属性线索的材质标为候选。导入结果可查 `unity-import.json`。

## 构建和任务

应用工厂目标为 `AzureUnityImportEditor`。
已有 CMake 缓存时，将该目标加入 `AZURE_EDITOR_PLUGINS` 后重新配置。
Windows 开发构建使用配置时的 Python 解释器与源码目录。
安装版使用安装目录下的 `share/AzureRender/tools/importers/unity`。
解释器需要 PyYAML、NumPy 和 Pillow。可用环境变量 `AZURERENDER_UNITY_PYTHON`
指定本机解释器的绝对路径。移动开发目录后重新配置构建。

项目插件持有 `EditorTaskService`。后台线程通过 `WindowsProcess` 启动编译器。
面板与自动入口共用 `unity.scan`、`unity.import` 和 `unity.cancel`。
`unity.status` 返回进度、清单、最近 128 条日志及输出。
单条子进程响应上限为 16 MiB。

每次只运行一项任务。帧末轮询在面板隐藏后仍继续。
编译只写入独占暂存目录，主线程在成功后执行同卷改名。
取消、失败或卸载时释放子进程和候选文件，已存在的目录保持原状。
生成工程按自己的插件清单打开。脚本运行库见[公共脚本](../../../assets_public/importers/unity/runtime/README.md)。
