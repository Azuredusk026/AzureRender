# AzureRender

开发前查阅[产物管理与任务收尾](docs/development/artifact-retention.md)。GPU 和重测统一排队，按需复用安装目录，验收后及时封存回收。

AzureRender 是一套以实时渲染为核心的 C++17 引擎。
Windows 编辑器与独立 Player 共用 Vulkan 渲染器、运行时和项目装配入口。
打开[星轨仪首帧报告](docs/acceptance/render-core/2026-12-20-source-review.md)，先查看主通道读写了哪些资源。
再沿[一帧的执行路径](docs/architecture/frame-walkthrough.md)从场景装配读到队列提交。

## 阅读入口

| 想做什么 | 从这里开始 |
| --- | --- |
| 不启动引擎，先看一张图如何编译 | 用浏览器打开[渲染图查看器](examples/render-graph/inspect.html)，比较单队列与跨队列的资源槽位 |
| 独立编译渲染图 | [无设备示例](examples/render-graph/README.md)只需要 C++17、CMake 和 Vulkan 头文件 |
| 检查实时渲染图与同像素路径 | [渲染管线工作台](docs/architecture/render-workbench.md)说明通道分组、资源交接、逐帧计时和对比操作 |
| 本机打开角色研究与工作台 | [独立包启动](docs/runtime/workbench-launch.md)说明路径对比、姿态预览、候选打包与移动核验 |
| 预览外观与动画 | [草稿预设](docs/runtime/workbench-presets.md)和[逐帧预览](docs/runtime/animation-workbench.md)说明会话历史、形态键和侧车文件 |
| 验证真实的场景、相机和灯光 | [星轨仪](examples/render-only/create_demo.py)用 Python 标准库生成五种材质和三盏灯 |
| 检查海浪和沙滩的衔接 | [潮汐岬](projects/OceanCoast/shore-interface.md)配置静态礁石，[坡岸断面](tests/ocean/shore-propagation.md)检查长波传播、绕石分流、破浪与退水 |
| 复拍海天与近岸影片 | [分镜验片](tests/ocean/sky-edit.md)提供五镜主片、独立远海片、近岸运镜、双机位整轮浪和同机位对照的制作步骤 |
| 打开浮标与观测站 | [海洋浮标](projects/OceanCloudsMesh/README.md)列出两关入口、下潜镜头、灯光和模型生成办法。[水体诊断](docs/runtime/environment-features.md#水体介质)可分别查看浪面、焦散和海雪 |
| 复拍《浮标下的观测站》 | [连续下潜](tests/ocean/sky-edit.md#连续下潜)说明 24 秒原速影片、近景短片和验片页的制作步骤。[礁区实拍](docs/acceptance/ocean/2026-12-25-reef-observatory.md)记录同帧对照与六个机位的实测结果 |
| 只审阅渲染引擎 | [导出源码包](docs/development/build-scopes.md#导出渲染源码)，按[独立工程说明](examples/render-only/README.md)编译 |
| 接入自己的项目 | 阅读[项目入口](src/gameplay/ProjectModule.hpp)、[纯渲染模块](examples/render-only/RenderOnlyModule.cpp)与[探索项目](examples/exploration/README.md) |
| 从编辑器制作游戏 | [项目中心](docs/tutorials/project-center.md)、[首个游戏](docs/tutorials/editor-first-game.md)与[发布指南](docs/runtime/game-publishing.md) |

## 当前可用能力

渲染器以场景视图为单元，组合风格化材质、分簇灯光、阴影、透明和后处理。
场景也可选择路径追踪或独立示例管线。图编译器规划依赖、临时资源和同步。
设备、驱动和内容会影响可用路径，验收范围见[项目现状](docs/project-status.md)。

| 职责 | 源码与设计 |
| --- | --- |
| 场景与帧输入 | [渲染器目录](src/scenes/BuiltinRendererCatalog.cpp)、[场景生命周期](src/scenes/CharacterSceneRenderer.cpp)、[视图与实例](src/scenes/CharacterInstances.cpp) |
| 着色与绘制 | [主材质](shaders/mesh.frag)、[分簇光照](src/render/ClusteredLightGrid.hpp)、[渲染管线](docs/architecture/render-pipeline.md) |
| 调度与设备 | [图编译](src/render/RenderGraph.cpp)、[帧执行](src/app/FrameExecutionHost.cpp)、[设备接口](src/rhi/Rhi.hpp)、[逻辑设备与后端](docs/architecture/render-pipeline.md#逻辑设备与后端) |
| 引擎与项目 | [构建目标](docs/architecture/build-targets.md)、[系统装配](docs/runtime/system-composition.md)、[源码导航](docs/development/source-navigation.md) |
| 脚本与项目数据 | [Lua 数据表](docs/runtime/scripts-gameplay.md#lua-数据表)将商品、剧情和本地化数据绑定到脚本实体，支持独立重载与失败恢复 |
| 游戏界面回放 | [滚动与点击](docs/runtime/editor-game-ui.md#自动验收)分别核对列表位置和实际命中的控件 |
| 日期与时间回放 | [会话日历](docs/runtime/scripts-gameplay.md#会话日历)在离线脚本中指定本地日期，用于跨日、日历与分时内容验证 |
| 房间装饰 | [模型和外观](docs/acceptance/npr-room/unlock-catalog.md#装饰模型和外观)按分类列出场景绑定、缩略图和解锁条件 |
| 房间分时交谈 | [独白与普通回应](docs/acceptance/npr-room/room-voice.md#独白与普通回应合包)按时段、工时和开关选择原声与动作 |
| 私有房间验收 | [主线入口与回看](docs/acceptance/npr-room/room-quality-tiers.md#主线入口与回看)、[计时交谈](docs/acceptance/npr-room/room-voice.md#计时交谈装配)、[环境购买](docs/acceptance/npr-room/ambient-access.md#独立预览回放)、[功能矩阵](docs/acceptance/npr-room/feature-matrix.md) |
| 房间附加剧情 | [窗景购买与附加剧情](docs/acceptance/npr-room/room-quality-tiers.md#窗景购买与附加剧情)、[城市窗景复核](docs/acceptance/npr-room/city-window.md#剧情期间的城市显隐) |
| 房间闲谈 | [跨日启动与休息交谈](docs/acceptance/npr-room/room-voice.md#跨日启动与休息交谈)、[闲谈装配](tools/npr_room/room_smalltalk.py) |

运行时提供组件、资产与生命周期。项目独立登记系统，在配置中选择动作和运行顺序。
物理使用 Jolt，动画采样使用 ozz。角色移动、关卡交互和任务规则各有对应入口。
角色示例的外部素材按[本机导入说明](projects/Core3CShowcase/README.md#本机资源)准备。

## 构建编辑器

以下命令从 `Project/AzureRender` 执行，适用于完整工作区。
配置 MSVC 2022、CMake、Ninja、Python 3、Vulkan SDK 和 vcpkg。
将 `VULKAN_SDK`、`VCPKG_ROOT` 指向安装目录，确保可用 `glslc` 与 `spirv-val`。
工具链和可选模块见[构建与使用](docs/getting-started.md)。

```powershell
./tools/msvc_env.bat cmake --preset msvc-release
./tools/msvc_env.bat cmake --build --preset msvc-release --target AzurePlayer AzureRender AzureGraphExample
./tools/msvc_env.bat ctest --test-dir build/ninja-msvc-release -R "^AzureGraph\." --output-on-failure --no-tests=error
```

使用[任务目录](docs/development/project-layout.md)创建星轨仪，生成首帧和一次主视图报告。
可以用编辑器打开同一个项目，对照关卡参数与实际输出。

```powershell
$run = python -B tools/artifact_cleanup.py --new-run orbit --planned-bytes 134217728
python -B examples/render-only/create_demo.py "$run/orbit"
$project = "$run/orbit/project.azureproject"
./build/ninja-msvc-release/AzurePlayer.exe --project $project --check-project
./build/ninja-msvc-release/AzurePlayer.exe --project $project --qa-camera scene --qa-light scene --fixed-frame-step --width 1280 --height 720 --capture-frames 1 --capture-dir "$run/frames" --render-graph-output "$run/view.json"
./build/ninja-msvc-release/AzureRender.exe --editor-project $project
```

在 `frames` 目录查看首帧，将 `view.json` 拖进[查看器](examples/render-graph/inspect.html)。
关闭编辑器，保留所需结果，再执行 `python -B tools/artifact_cleanup.py --finish $run`。

## 工程与证据

- [渲染核心与引擎分层](docs/plans/2026-12-20-render-core.md)记录实施范围、测试与复验条件。
- [Filament 借鉴评估](docs/research/2026-12-20-filament.md)比较模块边界、材质变体和分簇光照。
- [开发总计划](docs/plans/azure-engine-plan.md)、[统一状态表](docs/plans/current-stage-status.md)和[协作与验收](docs/development-workflow.md)说明进度及设备要求。
- [变更记录](CHANGELOG.md)、[专题与验收索引快照](docs/history/2026-12-20-engine-index.md)和[独立论文基准](experiments/thesis/README.md)提供历史依据。

## 资产与许可

公共测试资源位于 `assets_public/`。本机授权素材位于 `assets_private/`，由各项目单独管理。
[第三方声明](THIRD_PARTY_NOTICES.md)列出依赖和许可。分发前需确认项目代码与所选内容的授权范围。

## 资源验证开发

资源验证分为加载检查、无设备契约和实机画面三层。
可从[资产与编辑器](docs/assets-and-editor.md)、[中庭运动与光照](docs/acceptance/nr/atrium-motion-and-lighting.md)与[历史专题索引](docs/history/2026-12-20-engine-index.md#资源验证开发)进入。
