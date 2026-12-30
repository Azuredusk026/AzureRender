# AzureRender 渲染核心

这是一个用 C++17 和 Vulkan 实现的实时渲染器。
可以先在浏览器查看一帧的依赖，再从源码构建一个带有三盏灯的星轨仪。
示例用五种材质绘制一个网格，场景和模型均可在本地生成。
结合[一帧的执行路径](../../docs/architecture/frame-walkthrough.md)阅读代码与验证用例。

## 核对源码包

发布记录提供压缩包的 SHA-256。先核对下载文件的摘要，再解压并进入源码包根目录。
随包的[校验工具](../../tools/cli/release/package_source_review.py)只需要 Python 标准库。
下例假设压缩包在上一级目录，文件名为 `AzureRender.zip`。

```powershell
Get-FileHash -Algorithm SHA256 ../AzureRender.zip
python -B tools/package_source_review.py --verify ../AzureRender.zip
```

工具读取压缩包并核对文件清单、内容摘要和文档相对路径。
该操作无需 Git。输出的提交标识可与发布记录对照。

## 从一帧读起

打开[渲染图查看器](../../examples/render-graph/inspect.html)，选择单队列示例。
在列表中点选 `shade`，检查光源分桶的写入者和颜色的读取者。
再切换队列模式，观察临时资源槽位与跨队列同步。
[独立示例](../../examples/render-graph/README.md)只需要编译器、CMake 和 Vulkan 头文件。

| 想回答的问题 | 从这里开始 |
| --- | --- |
| 哪个模块决定项目行为 | [项目入口](../../src/gameplay/ProjectModule.hpp)和[空项目实现](../../examples/render-only/RenderOnlyModule.cpp) |
| 怎样观察单个材质分量 | [视图诊断](../../docs/architecture/frame-walkthrough.md#视图诊断)与[参数验证](../../tests/CommandLineTests.cpp) |
| 这一帧需要哪些通道 | [帧录制](../../src/app/AzureRenderFrame.cpp)和[场景图声明](../../src/scenes/CharacterGraph.cpp) |
| 未使用的通道何时被裁剪 | [图编译](../../src/render/RenderGraph.cpp)和[依赖调度](../../src/render/graph/RenderGraphSchedule.cpp) |
| 多个对象怎样共用一份灯光索引 | [分簇光照](../../src/render/ClusteredLightGrid.hpp)和[范围检查](../../tests/ClusteredLightReceiverTests.cpp) |
| 材质如何求值并参与合成 | [主材质](../../shaders/mesh.frag)和[着色程序声明](../../cmake/AzureSceneShaders.cmake) |
| 如何在没有 GPU 的情况下检查录制逻辑 | [空设备](../../src/rhi/NullRhi.cpp)和[录制测试](../../tests/NullRhiPassTests.cpp) |
| 如何核对着色器重载和回滚 | [重载服务](../../src/devtools/ShaderHotReloader.cpp)、[候选测试](../../tests/HotReloadTests.cpp)与[进程检查](../../tests/ProcessRunnerTests.cpp) |

## 构建两个宿主

以下命令从**解压后的源码包根目录**执行。
Windows x64 需要 MSVC 2022、CMake、Ninja、Python 3、Vulkan SDK 和 vcpkg。
将 `VULKAN_SDK` 和 `VCPKG_ROOT` 指向本机安装目录，确认 SDK 提供 `glslc` 和 `spirv-val`。
首次配置按 [vcpkg 清单](../../vcpkg.json)安装依赖，需要访问依赖源或已有缓存。

```powershell
$toolchain = Join-Path $env:VCPKG_ROOT "scripts/buildsystems/vcpkg.cmake"
./tools/msvc_env.bat cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$toolchain"
./tools/msvc_env.bat cmake --build build/release --parallel 4
./tools/msvc_env.bat ctest --test-dir build/release --output-on-failure --no-tests=error
```

默认构建 Player、编辑器和渲染相关的独立检查。
检查包括项目迁移后的真实加载和屏幕效果热更新，验证时无需创建图形设备。

只研究着色器重载时，完成配置后可单独构建测试程序。
它调用 SDK 的 `glslc` 编译一份小型程序，检查依赖变更、取消及候选回滚。
以下两条命令省去宿主和场景的编译。

```powershell
./tools/msvc_env.bat cmake --build build/release --target AzureHotReloadTests
./tools/msvc_env.bat ctest --test-dir build/release -R '^AzureRender\.HotReload$' --output-on-failure --no-tests=error
```

两种宿主都链接纯渲染项目，项目系统列表为空。
物理和动画保留运行时适配，分别使用 Jolt 和 ozz。
示例场景只使用渲染、资产加载和相机。

## 生成项目与首帧

[场景生成器](../../examples/render-only/create_demo.py)只依赖 Python 标准库。
输出目录须为新路径，运行时需要支持相应 Vulkan 功能的设备。
在上一步的源码包根目录执行以下命令。

```powershell
python -B examples/render-only/create_demo.py build/orbit
$project = "build/orbit/project.azureproject"
./build/release/AzurePlayer.exe --project $project --check-project
./build/release/AzurePlayer.exe --project $project --qa-camera scene --qa-light scene --width 1280 --height 720 --fixed-frame-step --capture-frames 1 --capture-dir build/orbit/frames --render-graph-output build/orbit/view.json
./build/release/AzureRender.exe --editor-project $project
```

在 `build/orbit/frames` 查看首帧，把 `build/orbit/view.json` 拖入查看器。
首帧应完整显示星轨仪、黄铜刻度盘和底座。
搜索 `scene-color` 可追踪场景主通道的写入与后处理的读取。
切换到 `capture` 查看保存图像之前的依赖。

示例采用超采样，场景相机垂直视场角为 39 度。
模型包含 54,312 个三角形，五组材质分别使用一个图元。
在 `build/orbit/assets/orbit.azurelevel` 中把 `fill` 的强度改为零。
观察白色瓷球的背光面和红色球体右侧的冷色高光。
再次运行时为帧目录和图报告指定新路径，保留首次结果。
图报告只记录一次主视图，通道顺序与资源区间不代表 GPU 耗时。

## 来源与范围

`source-manifest.json` 记录原始提交以及包内各文件的字节数和 SHA-256。
源码包保留场景、路径追踪、图示例和本机编译需要的资源。
探索玩法、私有素材、托管脚本实验、黑洞示例及完整工作区验收均在包外。
[第三方声明](../../THIRD_PARTY_NOTICES.md)说明依赖来源和各自的许可范围。

本包供代码审阅和构建验证。
原作者代码的发布许可由项目所有者决定，第三方声明只覆盖列出的依赖。
