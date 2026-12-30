# 项目编辑器插件

项目在 `.azureproject` 的 `plugins` 数组中选择编辑器插件。
应用在组合入口提供进程内 C++ 工厂。
编辑器打开项目时装配实例。Player 只加载运行契约。

```json
{
  "plugins": [
    "inspector",
    {"id":"metrics","enabled":true,"config":{"step":3}},
    {"id":"offline","enabled":false}
  ]
}
```

每项可以是标识符，也可以是包含 `id` 的对象。
`enabled` 默认为真，`config` 默认为空对象。
缺省清单与空数组均表示关闭所有项目插件。
最多声明 64 项，标识符长度为 1 至 128 字节。
标识符可含英文字母、数字、点、连字符和下划线。
清单拒绝重复标识、未知字段和缺少依赖的启用项。
禁用项允许在当前工具链中缺席。

## 头文件选择

自定义工厂使用 [ExtensionFactories.hpp](../../src/extensions/ExtensionFactories.hpp) 中的通用注册表。
编辑器插件使用 [EditorExtensions.hpp](../../src/extensions/EditorExtensions.hpp) 中的两类工厂。
实现安装逻辑时在源文件引入 [EditorPluginContext.hpp](../../src/editor/plugins/EditorPluginContext.hpp)。
需要同时装配导入、渲染和编辑能力的宿主可以使用 [ExtensionRegistry.hpp](../../src/extensions/ExtensionRegistry.hpp)。

编辑会话只声明运行时对象的访问入口。
调用对象方法的源文件按需引入 `runtime/GameRuntime.hpp` 或 `runtime/PresentationRuntime.hpp`。

## 注册与生命周期

应用使用 `EditorPluginRegistry` 注册 API 版本 1 的工厂。
先注册依赖，再注册使用者。项目列表顺序不影响装配。
`EditorSession` 持有目录与当前项目的 `EditorPlugins`。
编辑器主线程在打开项目和切换项目时组装候选注册表。
普通文档切换保留项目注册表。

插件在 `IEditorPlugin::install` 中只向候选集合注册。
`target` 与 `config` 供注册期间读取。
`session` 供挂载后的回调使用。
安装时出现错误会放弃候选集合，保留原项目。
安装失败的实例也会收到 `shutdown`。
面板先释放，插件按依赖逆序关闭。
关闭函数需容忍部分安装，且不能抛出异常。

| 入口 | 生命周期与用途 |
| --- | --- |
| `panels` | 注册 `IEditorPanel` 工厂，注册名与面板 ID 分别去重 |
| `commands` | 注册查询与事务，菜单和自动工具共用 `EditRegistry` |
| `documents` | 为每个文档按需构造类型化服务，关闭标签页时释放 |
| `assets` | 将资产类型映射到操作名 |
| `overlays` | 注册三维辅助线或视口画布绘制回调 |
| `diagnostics` | 由 `diagnostic.provider` 携带提供者 ID 发起检查 |
| `views` | 贡献工作台控件、帧末回调、界面预览与观察值 |

`EditorSession::documentService<T>()` 使用当前文档的服务实例。
工厂抛出异常或返回空值时，宿主保留重试机会。
面板通过 `PanelContext::ui()` 访问当帧缩放与控件坐标登记入口。
画布回调使用屏幕矩形与渲染尺寸进行坐标换算。
插件在回调结束时释放对帧内对象的引用。

`plugin.describe` 返回已安装插件的标识符与执行顺序。
`AzureEditor.Plugins` 使用独立的计数器插件检查挂载和卸载。
检查覆盖注册失败回退、服务隔离和重新打开。

## 叙事工作区

在项目清单中写入 `"plugins":["narrative"]` 即可启用叙事工作区。
已有项目可保留原有剧本与关卡。
示例见 [最小工程](../../examples/narrative/README.md)。
关闭插件后继续使用普通关卡、资源与视口服务。

`editor.workspace` 在同一次观察中返回 `document` 和当前文档的 `storySource`。
观察热重载时固定 `document.documentId`，按 `storySource.generation` 和 `rejected` 判断替换结果。
`storyTimeline` 只在时间轴工具中出现。卸载插件后，两项观察值一起移除。
编辑请求仍携带基准版本，热重载前取得的旧版本会被拒绝。

应用入口调用构建时生成的工厂目录。
核心 `AzureEditor` 提供编辑上下文和扩展点。
`AzureRenderHost` 通过可选服务获取分层预览帧。
未注册服务时使用场景快照。

`services` 按类型提供项目期接口。
命令服务持有对应文档，卸载时撤销项目执行资格。
文档服务先于项目插件释放。
重新打开同名项目会创建新文档和新面板。

## 构建装配

[模块清单](../../src/plugins/PluginTargets.cmake)独立指定两份工厂列表。
`AZURE_EDITOR_PLUGINS` 只用于编辑器。`AZURE_RUNTIME_PLUGINS` 供两个应用共用。
两者均为按注册顺序排列的 CMake 目标列表。空字符串表示空目录。

模块的构建文件使用 `azure_plugin_entry` 声明目标、类别、头文件和入口名称。
类别为 `Editor` 或 `Runtime`。
入口接收对应的 `EditorPluginRegistry&` 或 `SystemRegistry&`。
应用选择目标后，`azure_link_plugins` 同步生成注册调用与私有链接。

项目文件只选择目录内的插件。注册发生在进入应用时，项目打开时创建实例。
关闭项目后，进程保留工厂目录以支持下一次打开。
构建列表发生变化时重新配置应用。仅修改项目清单时重新打开项目。

测试构建可显式链接 `AzureEditorBare`。
它和 `AzureRender` 复用同一主程序、编辑器与宿主，两个工厂目录均为空。
`tests/python/test_editor_plugins.py --bare` 验证启动和缺失工厂时的回退。
[边界检查](../../tools/cli/maintenance/check_module_boundaries.py)核对应用、宿主和空目录的依赖。

## 接入独立编辑插件

1. 在插件目录实现 [IEditorPlugin](../../src/extensions/IEditorPlugin.hpp) 和一个注册函数。
   函数使用 `EditorPluginRegistry::registerFactory` 注册描述和构造器。
   工厂标识符与项目清单中的 `id` 一致。
2. 使用独立 CMake 目标链接 `AzureEditor` 并调用 `azure_plugin_entry`。
   由[模块清单](../../src/plugins/PluginTargets.cmake)引入目标的构建文件。
   [叙事目标](../../src/plugins/narrative/NarrativeTargets.cmake)给出声明形式。
3. 在应用的 `AZURE_EDITOR_PLUGINS` 列表中加入该目标，重新配置并构建。
   工厂顺序遵循依赖，面板名称、服务类型和命令名称分别保持唯一。
4. 在项目清单中启用插件，打开工程。通过 `plugin.describe` 核对激活顺序，
   再打开未启用该插件的工程，检查命令、视口叠加层与面板的回收。

[计数器插件测试](../../tests/EditorPluginTests.cpp)提供可编译的最小实现。
它把面板、资产操作、画布、诊断、命令和文档服务放在同一生命周期内。
[叙事插件](../../src/plugins/narrative/NarrativePlugin.cpp)展示了工作台和视口预览服务的注册。
项目侧的[指令定义](narrative-commands.md)由叙事插件读取，增删指令时只重载该项目的数据。

## 已编译依赖复核

常规检查对照 CMake File API 与源码中的包含关系。
`editorApi` 统计注册表、编辑器上下文、插件上下文和会话头文件的间接依赖。
这些头文件保持独立，播放循环、运行期表现和场景渲染器由具体使用者引入。
带引号的路径先查当前目录，尖括号路径从目标的包含目录开始。
工具还会追踪宿主的私有头文件目录以及生成的应用目录。

在 Ninja 构建中完成两个应用与 `AzureEditorBare` 链接后，
为 `check_module_boundaries.py` 增加 `--ninja <可执行文件路径>`。
检查器只读取 Ninja 目标与编译器记录，不触发编译。
`compiledHosts` 分目标列出对象数和实际引用的项目文件数。
两个应用实际链接叙事模块时，检查还覆盖执行器、文档库与玩法契约。
执行器只读自身和玩法契约。文档库另外允许题注与数据集两种基础头文件。
缺少对象、依赖记录不完整或 Ninja 标记过期时，此项复核失败。
更改源文件后需先完成增量构建。
