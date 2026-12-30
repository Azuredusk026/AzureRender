# 构建范围与来源核验

## 目标选择

构建在已配置的 MSVC、Vulkan 和托管开发环境中执行。
命令从 `Project/AzureRender` 目录启动。
日常短检选择运行目标和本轮相关的测试目标。
集中交付执行全部配置目标及正式回归。

| 参数 | 构建范围 | 收据范围 |
| --- | --- | --- |
| `build` | 全部配置目标 | 运行程序、着色器及已配置模块 |
| `build --runtime-only` | 运行程序与契约目标 | 对应运行产物及模块 |
| `build --test-target NAME` | 运行目标及指定可执行测试 | 运行产物及所选测试程序 |
| `verify` | 读取已有收据 | 源码、产物和所选测试身份 |

`--test-target` 可重复使用，目标名称按首次出现去重。
运行目标包含编辑器、Player、资源工具和材质验证器。
Windows 同时构建独立游戏启动器。
启用的托管和着色模块按配置共同构建及核验。

## 着色程序范围

`AzureRuntimeShaders` 生成编辑器和 Player 所需的运行程序。
`AzureRenderShaders` 汇总运行程序和已启用的测试探针。
探针位于 `shaders/probes/`，单独构建宿主时只要求运行程序。
运行范围的来源收据只记录顶层 SPIR-V，完整与选测范围另计现有探针。

增量构建目录可能保留先前启用的变体。
核对发行内容时，将 `RuntimeShaders` 组件安装到空目录。
按[热重载清单](shader-hot-reload.md)核对输出名与程序字节。

## 导出渲染源码

[审阅包](../../examples/render-only/README.md)使用纯渲染项目，保留 Player 和编辑器。
在引擎根目录选定提交和新路径，按如下方式生成并核对源码。
导出只读取该提交的 Git 对象。已有文件保持原样。

```powershell
$revision = git rev-parse HEAD
$dir = "dist/source-review"
New-Item -ItemType Directory -Force $dir | Out-Null
$zip = "$dir/AzureRender-$($revision.Substring(0, 9)).zip"
python -B tools/package_source_review.py --revision $revision --output $zip
python -B tools/package_source_review.py --revision $revision --verify $zip
```

单用 `--verify` 检查包内清单、路径、类型和文件摘要。
提供 `--revision` 时，工具从本地提交重新选取输入，逐项比对来源。
清单可用于复核文件内容。提交身份和对外发布授权需另行确认。

校验工具随包分发，读者可在解压后的目录中离线复核原始压缩包。
导出和校验都会核对文档相对链接，并检查常见的本机路径、私有素材路径和私钥标头。
这些检查覆盖固定模式，发布前仍需人工审阅源码和声明。

[文件选择规则](../../tools/cli/release/package_source_review.py)限定源码、构建脚本、测试和公共资源。
解压后首层的构建文件来自[审阅入口](../../examples/render-only/ReviewRoot.cmake)。
黑洞示例引用外部着色实现，来源条款待复核，该包省略相关渲染器和四个程序。
工作区继续编译并验证完整示例。

## 核对文档站

引擎首页和[一帧的执行路径](../architecture/frame-walkthrough.md)提供源码入口。
在引擎目录使用已安装文档依赖的 Python 环境。
按顺序检查链接规则、文档规范和静态站点。

```bash
python -B tests/python/test_docs_source_links.py
bash tools/check_docs.sh
python -B -m mkdocs build --strict
```

[站点链接规则](../../tools/docs_source_links.py)使用 Git 跟踪清单核对源码和验收附件。
页面指向仓库主分支，核对某次构建时以对应提交为准。
站点保留验收说明，附件通过仓库链接访问。
只在工作区可见的资料显示为本机资料，原始 Markdown 保留本地入口。

## 日常命令

批处理入口使用 Python 的绝对路径。
以下命令构建运行产品和相机测试程序。

```powershell
$taskRoot = (Get-Location).Path
$taskPython = Join-Path $taskRoot "build/reinstall-environment/venv/Scripts/python.exe"
$taskBuilder = Join-Path $taskRoot "tools/build_provenance.py"
.\tools\msvc_env.bat $taskPython -X utf8 $taskBuilder build --source $taskRoot --build-dir "$taskRoot/build/ninja-msvc-release" --config Release --test-target AzureCameraSystemTests
```

对应测试通过 CTest 的实际注册名称选择。
构建收据只声明编译及产物核验结果。
测试结果由所属 CTest 或专项检查另行记录。

```powershell
.\tools\msvc_env.bat ctest --test-dir build/ninja-msvc-release -R "^AzureRuntime.CameraSystem$" --output-on-failure
```

Debug 使用对应构建目录和配置参数。
集中构建调用 `build`，并选择完整回归范围。

## 收据与失败

`build-provenance.json` 保存源码和产物 SHA-256。
源码输入包括编入宿主的项目模块、渲染图示例及随源码编译的第三方实现。
其他示例工程的内容独立维护。
`buildScope` 列出完整、运行或运行加测试的构建范围。

所选测试程序具有独立的产物路径映射。
源码变化、产物缺失及已记录产物篡改均使验证失败。

引擎契约同时核对文件清单与对应字节。
着色程序和已启用模块的输出进入产物摘要。
文件摘要通过固定大小的数据块计算。
失败构建和途中源码变化保留既有收据。

完整画质、性能、设备及长跑使用所属正式门禁。
本轮验证范围见[构建流程验证](../acceptance/recovery/scoped-build-provenance.md)。
