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

## 游戏打包复验

[打包用例](test_game_package.py)默认安装引擎、发布游戏并在隔离路径回放。
使用 `--installed-engine` 时，测试先复制现有安装，再走同一验证流程。
共享队列可对使用 `--build-dir` 的用例分段执行。

1. 在独立脚本命令中沿用 `AzureEngine.GamePackage` 的参数，附加 `--publish-only`。
   发布阶段验证编辑器动作、文件清单和依赖缺失后的回滚，输出 `publicationSha256`。
2. 将该值作为 `AZURE_GAME_PUBLISH_SHA256` 仅传给本次 CTest 进程。
   执行 `AzureEngine.GamePackage`，核对[阶段输入](game_package_fixture.py)并运行搬迁回放。
3. 回放检查通过后以 CTest 结果和 `summary.json` 为准。
   发布阶段的输出仅用于接续，任一输入变化须重新发布。

## 分段采集

[面部边缘光](test_face_masked_rim_gpu.py)、[表面叠加](test_opaque_surface_overlays_gpu.py)与[描边投影](test_outline_projection_gpu.py)可在多次调度中采集。
描边按原场景顺序执行，分段时保持材质引用编号一致。
中间报告标为 `partial`，最后一批按独立参考图核对每组最后八帧。
默认 CTest 直接执行全部场景。接续时保持主程序、脚本、着色器和运行目录一致。

1. 沿用 CTest 的解释器、工作目录和参数，附加 `--output <新目录> --stage-count <累计数量>`。
   数量必须小于完整计划，并为最后一次运行保留新场景。
2. 记录新目录中的 `prefix.json` 及命令输出的 SHA-256。
   下一阶段只向当前进程传入 `AZURE_CAPTURE_PREFIX` 和 `AZURE_CAPTURE_PREFIX_SHA256`。
   继续采集时指定新的目录和更大的累计数量。
3. 最后一批执行原 CTest。[采集入口](project_capture.py)重新生成每个项目，核对输入文件、命令与已有帧。
   [完整性检查](../../tools/gpu_capture_prefix.py)拒绝缺页或输入变化。
   全部像素、日志和跨场景断言通过后，才计入整项结果。

## 添加用例

1. 以 `test_` 开头命名。命令参数解析和进程启动放在主入口内。
2. 引用工具前导入 `engine_paths`。按 `ROOT`、`TOOLS` 和 `TESTS` 定位各类输入。
   通过 `importlib` 按名称加载工具时同样先导入路径模块。
   使用独立进程检查入口，再运行整组发现。两种方式分别验证搜索路径与用例集合。
3. 多方共用的项目数据放入[项目数据模块](../../tools/project_data.py)或[公共夹具](../../tools/fixtures/README.md)。
4. 按职责在 `tests/cmake/` 登记名称、所需参数、标签与超时。保留已有的 CTest 名称。

交付和平台跳跃测试共用[测量样本](delivery_fixtures.py)。
多个用例共用的数据放在独立模块，以免重复发现测试类。
生产模块从各自的实现目录导入，测试入口只负责验证。
[Unity 导入器测试](../importers/unity/)继续由导入器工作线维护。
叙事玩法回归入口为 [test_narrative_gameplay.py](test_narrative_gameplay.py)。
