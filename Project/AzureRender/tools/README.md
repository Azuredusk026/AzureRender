# 工具与回归入口

| 工作 | 维护位置 | 入口与职责 |
| --- | --- | --- |
| 资产制作、构建发布与仓库维护 | [命令目录](cli/README.md) | [资产](cli/assets/)、[发布](cli/release/)和[维护](cli/maintenance/)分别管理参数、实现与依赖 |
| 外部工程导入 | [导入器](importers/) | [Unity 导入流程](importers/unity/README.md)维护格式适配及运行库。[导入器测试](../tests/importers/unity/)按来源组织 |
| 回归与复验 | [Python 测试](../tests/python/README.md) | 独立脚本和 `unittest` 维护断言。[CTest 清单](../tests/cmake/Workspace.cmake)登记宿主、设备和启动参数 |
| 历史项目 | [工具归档](../archive/README.md) | [启动器](../archive/run.py)解析冻结依赖。历史证据保留原有输入和命令 |

## 公共代码

项目生成与渲染回放通过[夹具](fixtures/README.md)共享输入和参考计算。
[项目数据](project_data.py)负责组件封装和 JSON 读写。
[端点通信](validation_endpoint.py)供编辑器和 Player 使用。

根目录保留已发布的调用路径、宿主通信和专题验证工具。
原生编译器、实验与应用辅助代码各自维护专题目录。
新增生产命令放入对应的 `cli/` 分组。
需要安装的脚本还须在[安装规则](../cmake/AzureInstallation.cmake)登记运行依赖。

## 查找与检查

从引擎根目录运行。测试与设备任务遵循[协作流程](../docs/development-workflow.md)。

```powershell
python -B tools/cli/assets/create_playable_project.py --help
python -B tools/cli/release/build_game.py --help
python -B tools/check_module_boundaries.py --help
python -B tests/python/test_tool_commands.py
```

[源码导航](../docs/development/source-navigation.md)列出命令和所属模块。
[目录规范](../docs/development/project-layout.md)说明新增路径、产物和提交检查。
