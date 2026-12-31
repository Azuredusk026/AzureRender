# AzureRender

开发前查阅[产物管理与任务收尾](docs/development/artifact-retention.md)与[文档总入口](docs/index.md)。
GPU 和重测统一排队，验收后及时封存回收。

AzureRender 是一套以实时渲染为核心的 C++17 引擎。
Windows 编辑器与独立 Player 共用 Vulkan 渲染器、运行时和项目装配入口。
打开[星轨仪首帧报告](docs/acceptance/render-core/2026-12-20-source-review.md)，先查看主通道读写了哪些资源。
再沿[一帧的执行路径](docs/architecture/frame-walkthrough.md)从场景装配读到队列提交。

## 阅读入口

| 想做什么 | 从这里开始 |
| --- | --- |
| 查看当前方向与工作线状态 | [开发总计划](docs/plans/azure-engine-plan.md)与[项目现状](docs/project-status.md) |
| 浏览独立渲染图编译 | 打开[渲染图查看器](examples/render-graph/inspect.html)，或参考[无设备示例](examples/render-graph/README.md) |
| 组合窗口与目标纹理的显示效果 | [视图配置、采样与提交寿命](docs/runtime/view-renderer.md) |
| 注册渲染功能与声明通道 | [渲染事件与视图生命周期](docs/architecture/render-pipeline.md#视图生命周期)、[分层与验证范围](docs/plans/2026-12-29-engine-contracts.md) |
| 检查实时渲染图与同像素路径 | [渲染管线工作台](docs/architecture/render-workbench.md)与[独立包启动](docs/runtime/workbench-launch.md) |
| 选择环境光与相机背景 | [环境面板](docs/runtime/environment-assets.md)、[工作室图库](assets_public/studiolights/README.md)和[静态网格毛发](docs/runtime/mesh-strands.md) |
| 预览外观与逐帧动画 | [草稿预设](docs/runtime/workbench-presets.md)和[逐帧预览](docs/runtime/animation-workbench.md) |
| 按项目启用编辑插件 | [工作区与服务](docs/architecture/editor-plugins.md)、[最小叙事工程](examples/narrative/README.md) |
| 新建和编辑视觉小说 | [从模板新建](docs/tutorials/project-center.md#新建视觉小说)、[车站示例](examples/visual-novel/README.md)、[雨线以南](examples/after-rain/README.md)、[玩家功能与制作验收](docs/acceptance/visual-novel/README.md)、[剧本与导演](docs/runtime/visual-novel.md)和[分层渲染](docs/architecture/layered-2d.md) |
| 导出可玩的 Windows 游戏 | [发布面板](docs/runtime/game-publishing.md#构建游戏)、[启动自检与便携 ZIP](docs/runtime/game-publishing.md#发行事务)和[车站示例的导出步骤](examples/visual-novel/README.md#导出独立游戏) |
| 将 Unity 文本工程导入独立 Player | [场景、预制体与烘焙时段](docs/architecture/unity-import.md)和[角色骨架与动画图](docs/architecture/unity-animation-binding.md) |
| 配置分时段灯光、程序化云层与星光 | [关卡光照与窗外天空](docs/runtime/lighting-scenarios.md)、[独立发布光照与角色材质](docs/runtime/lighting-scenarios.md#独立发布光照配置)、[四时段实拍与帧时](docs/acceptance/a2-room-lighting-2026-12-29.md) |
| 设置三阶阴影、边缘光、逆光透射与发光动画 | [风格化赛璐璐材质与贴图槽位](docs/runtime/stylized-toon-material.md)、[自发光颜色曲线](docs/runtime/stylized-toon-material.md#自发光颜色动画) |
| 验证真实场景、相机与灯光 | [星轨仪](examples/render-only/create_demo.py)用 Python 标准库生成五种材质和三盏灯 |
| 复拍海天与浅水观测站 | [海洋浮标](projects/OceanCloudsMesh/README.md)、[分镜验片](tests/ocean/sky-edit.md#连续下潜)与[浅海复拍](docs/acceptance/ocean/2026-12-26-lagoon.md) |
| 制作网格毛发 | [小熊猫网格制作](projects/ember-grove/authoring/README.md)与[网格毛发计划](docs/plans/2026-12-30-mesh-strands.md) |
| 试玩暮林小熊猫 | [启动与接入](projects/ember-grove/README.md)、[交互与分层](projects/ember-grove/GAME-GUIDE.md)和[实机验收](docs/acceptance/strands/2026-12-30-ember-grove.md) |
| 操作 Manny 在沙丘滑行 | [风痕沙海](projects/dune-sea/README.md)、[颗粒地表](docs/runtime/granular-surface.md)与[地表运动](docs/runtime/system-composition.md#地表运动) |
| 只审阅渲染引擎 | [导出源码包](docs/development/build-scopes.md#导出渲染源码)，按[独立工程说明](examples/render-only/README.md)编译 |
| 接入项目或制作游戏 | [项目入口](src/gameplay/ProjectModule.hpp)、[项目中心](docs/tutorials/project-center.md)、[首个游戏](docs/tutorials/editor-first-game.md) |

## 当前可用能力

渲染器以场景视图为单元，组合风格化材质、分簇灯光、阴影、透明和后处理。
图编译器规划依赖、临时资源与同步。设备与验证边界见[项目现状](docs/project-status.md)。

| 职责 | 源码与设计 |
| --- | --- |
| 场景与帧输入 | [渲染器目录](src/scenes/BuiltinRendererCatalog.cpp)、[场景生命周期](src/scenes/CharacterSceneRenderer.cpp)、[视图与实例](src/scenes/CharacterInstances.cpp) |
| 渲染功能 | [设备、视图与帧](docs/architecture/render-view-resources.md)、[标准帧数据](src/render/UniversalFrameData.hpp)、[天空与阴影示例](src/scenes/SampleRenderFeatures.cpp) |
| 着色与绘制 | [主材质](shaders/mesh.frag)、[分簇光照](src/render/ClusteredLightGrid.hpp)、[渲染管线](docs/architecture/render-pipeline.md) |
| 视图效果 | [体积组件与视图设置](docs/architecture/volume-components.md)、[镜头混合与注册](src/runtime/VolumeComponents.cpp) |
| 相机与输出 | [相机栈](docs/architecture/camera-stack.md)、[来源注册](src/runtime/camera/CameraRegistry.hpp)、[相机投影](docs/runtime/camera-projection-offset.md) |
| 声明项目组件 | [反射与注册](docs/runtime/reflection.md)、[探索示例](examples/exploration/README.md) |
| 查阅历史项目脚本 | [工具归档](archive/README.md) |
| 准备验证输入 | [工具夹具](tools/fixtures/README.md)、[数据协议](tools/project_data.py) |
| 运行 Python 测试 | [用例与发现规则](tests/python/README.md)、[CTest 登记](tests/cmake/Workspace.cmake) |
| 制作项目与资产 | [生产命令](tools/cli/README.md)、[资产制作](tools/cli/assets/) |
| 检查仓库和管理产物 | [维护命令](tools/cli/maintenance/)、[协作流程](docs/development-workflow.md) |
| 构建与发布工程 | [发布命令](tools/cli/release/)、[交付说明](docs/runtime/engine-delivery.md)、[游戏打包复验](tests/python/README.md#游戏打包复验) |
| 核对发布清单 | [候选包清单](tools/cli/release/write_rc_manifest.cmake)、[安装验证](tools/cli/release/verify_install_manifest.cmake) |
| 复查渲染、相机与运行时契约 | [实施索引](docs/plans/2026-12-29-engine-contracts.md)、[验收结果](docs/acceptance/render-core/2026-12-29-engine-contracts.md) |
| 检查视图特性、相机体积和帧预算 | [视图渲染](docs/runtime/view-renderer.md)、[逐帧验收](docs/acceptance/a2-view-execution-2026-12-31.md) |
| 定位工具与测试 | [职责与入口](tools/README.md)、[命令行](tools/cli/README.md)、[Python 用例](tests/python/README.md) |
| 管理会话服务 | [挂载顺序与生命周期](docs/architecture/runtime-services.md)、[固定步调度](src/runtime/GameRuntime.cpp) |
| 调度与设备 | [图编译](src/render/RenderGraph.cpp)、[帧执行](src/app/FrameExecutionHost.cpp)、[设备接口](src/rhi/Rhi.hpp) |
| 引擎与项目 | [构建目标](docs/architecture/build-targets.md)、[系统装配](docs/runtime/system-composition.md)、[源码导航](docs/development/source-navigation.md) |
| 二维内容与演出基础 | [二维内容](docs/runtime/scene-2d.md)、[Lua 数据表](docs/runtime/scripts-gameplay.md#lua-数据表)、[会话日历](docs/runtime/scripts-gameplay.md#会话日历) |
| 游戏界面与回放 | [滚动与点击](docs/runtime/editor-game-ui.md#自动验收)、[Windows 发布](docs/runtime/game-publishing.md) |

运行时提供组件、资产与生命周期。项目独立登记系统，在配置中选择动作和运行顺序。
物理使用 Jolt，动画采样使用 ozz，目前均按需维护。

## 构建编辑器

以下命令从 `Project/AzureRender` 执行，适用于完整工作区。
配置 MSVC 2022、CMake、Ninja、Python 3、Vulkan SDK 和 vcpkg。
工具链和可选模块见[构建与使用](docs/getting-started.md)。

```powershell
./tools/msvc_env.bat cmake --preset msvc-release
./tools/msvc_env.bat cmake --build --preset msvc-release --target AzurePlayer AzureRender AzureGraphExample
./tools/msvc_env.bat ctest --test-dir build/ninja-msvc-release -R "^AzureGraph\." --output-on-failure --no-tests=error
```

使用[任务目录](docs/development/project-layout.md)创建星轨仪，生成首帧和一次主视图报告。

```powershell
$run = python -B tools/artifact_cleanup.py --new-run orbit --planned-bytes 134217728
python -B examples/render-only/create_demo.py "$run/orbit"
$project = "$run/orbit/project.azureproject"
./build/ninja-msvc-release/AzurePlayer.exe --project $project --check-project
./build/ninja-msvc-release/AzurePlayer.exe --project $project --qa-camera scene --qa-light scene --fixed-frame-step --width 1280 --height 720 --capture-frames 1 --capture-dir "$run/frames" --render-graph-output "$run/view.json"
./build/ninja-msvc-release/AzureRender.exe --editor-project $project
```

在 `frames` 目录查看首帧，将 `view.json` 拖进[查看器](examples/render-graph/inspect.html)。
关闭编辑器后执行 `python -B tools/artifact_cleanup.py --finish $run`。

## 工程与证据

- [文档总入口](docs/index.md)、[开发总计划](docs/plans/azure-engine-plan.md)与[项目现状](docs/project-status.md)。
- [协作与验收](docs/development-workflow.md)、[文档规范](docs/documentation-standard.md)与[统一状态表](docs/plans/current-stage-status.md)。
- [2026-12-26 规划归档](docs/history/2026-12-26-planning/index.md)与[2026-12-20 索引快照](docs/history/2026-12-20-engine-index.md)。
- [变更记录](CHANGELOG.md)与[独立论文基准](experiments/thesis/README.md)。

## 资产与许可

公共测试资源位于 `assets_public/`。本机授权素材位于 `assets_private/`，由各项目单独管理。
[第三方声明](THIRD_PARTY_NOTICES.md)列出依赖和许可。分发前需确认项目代码与所选内容的授权范围。
