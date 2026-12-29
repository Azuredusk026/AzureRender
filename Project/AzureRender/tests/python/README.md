# Python 测试

通用 Python 用例归本目录维护。在引擎根目录使用主构建配置的解释器。
[路径模块](engine_paths.py)提供引擎、工具和同级用例目录。
按文件直接启动和通过 `unittest` 发现时都能定位资源。

## 运行

```powershell
python -B tests/python/test_tool_fixtures.py
python -B -m unittest discover -s tests/python -p "test_endfield_native*.py"
python -B -m unittest discover -s tests/python -p "test_*.py"
```

完整发现会导入脚本并运行其中的 `unittest` 用例。
依赖包括 NumPy、Pillow 和项目验证环境中的其他包。
着色器用例从主构建读取 `shader-reload.json` 和编译器路径。
默认目录是 `build/ninja-msvc-release/`，可用 `AZURE_TEST_BUILD_DIR` 指定其他构建。
CTest 优先使用本次配置传入的目录与工具。

构建登记测试还需在 `PATH` 中找到 CMake、CTest 和 Ninja。
使用 Visual Studio 随附工具时，可运行以下命令。

```powershell
.\tools\msvc_env.bat python -B -m unittest discover -s tests/python -p "test_*.py"
```

需要 Player、编辑器、设备或额外实参的命令由 [CTest](../cmake/Workspace.cmake) 传参。
这些命令仅在显式启动时执行。共享工作区按[调度流程](../../docs/development-workflow.md)复验。

## 添加用例

1. 以 `test_` 开头命名。命令参数解析和进程启动放在主入口内。
2. 引用工具前导入 `engine_paths`。按 `ROOT`、`TOOLS` 和 `TESTS` 定位各类输入。
3. 多方共用的项目数据放入[项目数据模块](../../tools/project_data.py)或[公共夹具](../../tools/fixtures/README.md)。
4. 按职责在 `tests/cmake/` 登记名称、所需参数、标签与超时。保留已有的 CTest 名称。

交付和平台跳跃测试共用[测量样本](delivery_fixtures.py)。
多个用例共用的数据放在独立模块，以免重复发现测试类。
生产模块从各自的实现目录导入，测试入口只负责验证。
[Unity 导入器测试](../importers/unity/)继续由导入器工作线维护。
叙事玩法回归入口为 [test_narrative_gameplay.py](test_narrative_gameplay.py)。
