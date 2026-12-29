# 历史项目工具归档

此处由仓库工具维护者保存已冻结的项目脚本、配置和复验夹具。
目录结构和内容按迁移时的 Git 树保留。项目资产和运行输出仍由各自的存储区管理。

| 目录 | 用途 | 迁移文件数 |
| --- | --- | ---: |
| [npr_room](npr_room/) | 房间装配、演出、控制器和验收工具 | 576 |
| [endfield_native](endfield_native/) | 特定来源的材质、动画、探针和关卡分析 | 72 |

[场景预览](endfield_native/build_scene_preview.py)从同级 `blender/` 导入并校验源码。
[依赖清单](blender/sources.json)另列六份同版本文件和 Git 提交，摘要按 LF 计算。
归档只读。日常制作使用 [tools/blender/](../tools/blender/) 维护的实现。

## 复验

从引擎根目录运行以下命令。启动器按包名执行脚本，支持相对导入及同级模块。
路径以本目录为基准，入口须为两个归档目录内的 Python 文件。

```powershell
python -B archive/run.py endfield_native/prepare_atrium_controls.py --help
python -B tests/python/test_tool_archive.py
```

[房间导入入口](../tools/npr_room.py)和[原生分析导入入口](../tools/endfield_native.py)保留既有模块名。
两个入口仅设置各自的子模块搜索目录。子模块从本目录读取。
旧版房间回放通过启动器读取验证协议和媒体用例。
Lua、C# 和 C++ 夹具沿用各自的解释器或构建工具。

新能力由[现行目录](../docs/development/project-layout.md)所属模块维护。
历史命令记录的输入、提交和输出属于当次实验。
迁移清单和复核依据见[工具验收](../docs/acceptance/render-core/2026-12-29-engine-contracts.md)。
