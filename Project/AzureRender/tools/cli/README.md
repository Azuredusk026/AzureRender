# 工具命令

本目录存放按职责维护的命令和可复用实现。示例均从引擎根目录执行。
从其他目录启动时，传入脚本的绝对路径。项目与输出路径由调用者选择。

## 资产制作

[资产命令](assets/)负责资源转换、项目生成、材质检查与模块编译。
脚本用自身位置定位引擎输入，生成记录包含实际实现路径与输入摘要。
安装时，模块编译器、类型生成器和 SPIR-V 布局库位于同一目录。

```powershell
python -B tools/cli/assets/create_physics_project.py --help
python -B tools/cli/assets/create_playable_project.py --help
python -B tools/cli/assets/convert_material_semantics.py --help
```

## 模块与入口

引擎工具把 `tools/` 作为模块搜索根。调用方使用 `cli.assets` 包。
命令行脚本支持独立启动，包内依赖使用相对导入。
[旧入口转发](__init__.py)支持已发布命令和现有外部导入。
转发器按名称解析实现，模块导入复用同一实例。

[命令回归](../../tests/python/test_tool_commands.py)覆盖隔离解释器、非仓库工作目录与空格路径。
[测试目录](../../tests/python/README.md)维护回归与发现规则。
冻结脚本及复验方式见[归档索引](../../archive/README.md)。
