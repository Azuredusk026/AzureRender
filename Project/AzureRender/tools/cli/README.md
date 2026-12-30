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

## 维护

[维护命令](maintenance/)管理构建产物、作用域检索、模块依赖和文档检查。
外部调度器通过旧模块名借用产物和资源服务。锁、类型与状态均由维护包持有。
[模块边界](maintenance/check_module_boundaries.py)检查目标、源文件及宿主传递包含关系。
检索配置与 [code_query.py](maintenance/code_query.py) 同目录。

```powershell
python -B tools/check_module_boundaries.py --help
python -B tools/cli/maintenance/code_query.py search CameraRegistry --scope tests --json
```

共用工作区的验证遵循[调度流程](../../docs/development-workflow.md)。
产物与收据遵循[维护规则](../skills/azurerender-artifact-maintenance/SKILL.md)。

## 发布

[发布命令](release/)负责构建输入登记、脚本绑定、运行库装配、打包和校验。
[安装规则](../../cmake/AzureInstallation.cmake)将独立脚本直接安装到 `share/AzureRender/tools/`。
项目发布工具与同级模块共同部署。安装环境支持隔离解释器。
[源码复核包](release/package_source_review.py)包含独立验证命令及其 Python 入口。

```powershell
python -B tools/cli/release/azure.py --help
python -B tools/build_game.py --help
python -B tools/package_source_review.py --help
```

## 独立脚本

[Windows 配置](maintenance/configure_windows.ps1)从引擎目录解析构建预设。
[材质转换](assets/inject_gltf_textures.js)与[纹理编解码](assets/bc5_normal_png.js)共用输入路径。
来源记录包含生成器、纹理源文件及编解码库的摘要。
[转换回归](../../tests/js/gltf_commands.js)用同一个三角网格验证新旧入口。
测试覆盖贴图注入、关节动画、网格拓扑和权重。

[发布门禁](release/run_release_gate.cmake)调用安装校验、运行库检查与候选包清单命令。
[安装复验](../../tests/cmake/InstallManifestRoundTrip.cmake)验证正常目录和内容异常。
[打包测试注册](../../tests/cmake/GamePackage.cmake)限定平台与构建配置。
持续集成沿用 `tools/` 下的公开入口。

## 模块与入口

引擎工具把 `tools/` 作为模块搜索根。
调用方按职责从 `cli.assets`、`cli.release` 或 `cli.maintenance` 导入模块。
命令行脚本支持独立启动，包内依赖使用相对导入。
[旧入口转发](__init__.py)支持已发布命令和现有外部导入。
转发器按名称解析实现，模块导入复用同一实例。

[命令回归](../../tests/python/test_tool_commands.py)覆盖隔离解释器、非仓库工作目录与空格路径。
[测试目录](../../tests/python/README.md)维护回归与发现规则。
冻结脚本及复验方式见[归档索引](../../archive/README.md)。
