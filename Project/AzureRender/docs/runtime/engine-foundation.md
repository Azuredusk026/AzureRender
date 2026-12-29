# 引擎基础与独立 Player

> 文档类型：运行时说明
> 状态：生效
> 更新日期：2026-12-20
> 适用范围：Windows 项目、运行时与 Player
> 源码入口：`CMakeLists.txt`、`src/runtime/`、`src/player/main.cpp`
> 关联测试：`ProjectTests.cpp`、`RuntimeLifecycleTests.cpp`、`test_player_cli.py`

## 职责与使用场景

G0 提供模块库、项目创建、版本化配置、资源挂载和独立 Player。AzureRender 提供现有编辑预览与渲染验收入口，AzurePlayer 提供项目运行入口。

| 构建目标 | 职责 | 项目内依赖 |
| --- | --- | --- |
| AzureFoundation | 诊断、资源定位和公共构建约束 | AzureBuildOptions |
| AzureAI | 可选模型请求、异步进程与版本协议 | AzureFoundation、AzureNativeProcess |
| AzureDevtools | 开发着色快照、后台编译与候选代次 | AzureBuildOptions、AzureNativeProcess |
| AzureGeometryProcess | 几何编译协议和候选生命周期 | AzureProcedural、AzureNativeProcess |
| AzureNativeProcess | [任务对象、管道与退出](../architecture/build-targets.md#工具进程) | AzureBuildOptions |
| AzurePlatform | GLFW 窗口、表面和路径选择 | AzureFoundation、AzureNativeArguments |
| AzureAssets | 模型、材质和动画数据 | AzureImageCodec |
| AzureAssetFormats | 导入导出、格式注册和转换 | AzureAssets、AzureAudioCodec |
| AzureRenderCore | 通道、管线与视图资源 | AzureGraph、AzureRhi、AzureAssets、AzureSceneSettings |
| AzureSceneRenderers | 场景实现与注册 | AzureRenderCore |
| AzureRuntime | 项目、关卡、资产、物理、输入和脚本 | AzureRenderCore、AzureReflection、AzureAssetFormats |
| AzureGameplay | 可装配角色、动画、相机与交互机制 | AzureRuntime |
| AzureExploration | 探索任务策略、旧项目配置与回放观测 | AzureGameplay |
| AzureRenderOnly | 空输入、空系统与场景模板 | AzureGameplay |
| AzureProjectRuntime | 应用装配、模板选择与脚本后端 | 根工程选择的项目模块、AzureGameplay、脚本模块 |
| AzureEditor | 编辑会话、相机控制和 Dear ImGui 界面 | AzureRuntime、AzurePlatform、AzureProjectRuntime、AzureAI |
| AzureRenderEngine | 共享帧循环与场景装配 | AzureSceneRenderers、AzurePlatform、AzureProjectRuntime、宿主服务 |
| AzureRenderHost | 编辑预览的 GPU 宿主 | AzureRenderEngine、AzureEditor、AzureDevtools、AzureGeometryProcess |
| AzurePlayerHost | Player 的 GPU 宿主 | AzureRenderEngine |

编辑器与 Player 分别编译前端，共用帧循环和渲染器。
宿主服务提供命令行、视图执行和验证会话。
所属清单与依赖方向见[构建目标与资源格式](../architecture/build-targets.md)。

项目配置选择运行系统与输入动作。应用模块提供兼容项目的默认组合。共享机制通过工厂注册，Runtime 消费公共系统接口。具体组合与顺序见[运行系统装配](system-composition.md)。

## 模块装配与依赖检查

`ModuleAssembly` 管理服务描述和启动关闭回调。服务使用稳定 ID、API 版本和依赖 ID。主线程完成注册与启动。装配对象拥有回调与运行状态。

`add(descriptor, start, stop)` 注册服务。`start(runtime)` 在启动前检查完整依赖图。缺失依赖、依赖环与版本错误得到拒绝。有效图按依赖顺序启动。

启动异常触发本次服务的失败清理。已启动服务按逆序关闭，失败服务也执行清理回调。清理回调应能处理部分初始化状态。`stop()` 与析构执行相同关闭规则。

关闭异常进入 `diagnostics()`，其余服务继续关闭。注册图在开始执行时封存，启动只执行一次。启动和注册要求装配对象的创建线程。回调捕获的服务与宿主必须存活到关闭结束。

启动失败诊断包含失败模块的 ID。原始异常继续向宿主传播。关闭回调处理自身的部分初始化状态。启动、关闭与析构均由装配对象的创建线程执行。

Player 装配运行世界与项目服务。编辑预览装配文档、运行世界和玩法服务。独立宿主夹具采用不同服务组合，验证同一生命周期。

`tests/registered-player/CMakeLists.txt` 提供独立构建夹具。它链接 `AzurePlayerHost` 并登记扩展组件。宿主调用公开注册入口完成扩展。实际链接命令用于检查编辑器依赖隔离。

依赖检查读取 CMake 文件 API 的真实目标图。检查还覆盖第一方头文件的传递引用。已知编译开关按目标定义求值。未知条件按两种分支检查。

共享组件值定义位于 `src/ecs/`。二进制文件读取属于 `src/resources/`。它们分别服务类型描述与资源读取。窗口与运行调度仍由各自模块实现。

从工程目录执行以下检查。首次创建文件 API 查询后需再配置一次。

```powershell
./tools/msvc_env.bat cmake --preset msvc-debug
python tools/check_module_boundaries.py --source . --build-dir build/ninja-msvc-debug
python tests/python/test_module_boundaries.py
```

## 数据与所有权

Project 持有规范化项目文件路径、项目标识、名称、资源挂载和启动场景。项目创建生成 UUID 格式标识，项目移动保持该标识。

RuntimeLifecycle 持有 World、场景节点映射、初始场景描述和延迟操作队列。实体的变换与可见性进入逐帧场景快照，节点身份组件保护节点映射免受实体编号复用影响。关闭清空系统、组件和待执行操作。

`SceneDocument::renderDescription()` 将节点和灯光转换为渲染描述。Player 每帧以共享只读描述传入 `SceneFrameData`，角色渲染器在更新统一缓冲、剔除和绘制快照前读取节点与灯光。已有节点的变换、隐藏和删除在该帧生效，资源集合按加载时顺序持有。

GPU 宿主持有设备、交换链、帧槽、任务池和分配器。场景渲染器持有其资源，并在 GPU 工作完成后卸载。所有权和同步依据 [RHI 同步](rhi-synchronization.md)与 [并行提交](parallel-submission.md)。

## 生命周期与时序

运行时状态为 Created、Running、Paused、Stopped。`start()` 从 Created 进入 Running。`pause()` 和 `resume()` 切换运行与暂停。`step()` 在 Paused 状态请求推进下一帧。

`stop()` 清空运行期数据，允许重复调用。

项目运行使用 60 Hz 固定步，每步先消费延迟操作，再执行 World、脚本和物理。暂停保持模拟时间，单步执行一个固定步。接口见 [物理与输入](physics-input.md)和 [脚本与玩法](scripts-gameplay.md)。

Player 的 P 键切换暂停，O 键推进一个暂停帧。

Player 读取项目及启动场景后创建 GPU 宿主。启动场景初始化运行时节点。主线程处理窗口事件和场景变更，渲染录制读取已生成的帧快照。结束后等待 GPU 完成并按依赖顺序释放资源。

## 接口契约

项目文件名为 `project.azureproject`，`schemaVersion` 为整数 1。字段包括 `id`、`name`、`mounts` 与 `startupScene`。

```json
{
  "schemaVersion": 1,
  "id": "de59f8f0-37df-4c61-bb6c-2b63b9da7b84",
  "name": "MyGame",
  "mounts": [{"name": "assets", "path": "assets"}],
  "startupScene": "assets:/startup.azscene"
}
```

挂载名使用小写字母、数字和下划线，`engine` 为内置资源入口。项目挂载路径相对于项目目录，规范化后的路径须位于项目目录。虚拟资源使用 `挂载名:/相对路径`。`engine:/assets_public/` 和 `engine:/shaders/` 通过 ResourceLocator 定位安装资源。

项目可以在挂载项中声明本机资源目录。
例如 `{"name":"assets","path":"assets","localPath":".azure/local/assets"}`。
加载器先校验两个路径都在工程目录内。
本机目录存在时，整个挂载使用该目录。
这样模型、动作图和关卡会一起切换。
本机路径缺失时使用 `path`。
本机路径指向文件或缺少启动关卡时，加载器报告错误。
编辑器和 Player 在打开工程时选择目录。
从模板创建项目时，`assets` 挂载按相同规则选择整套资源。
新项目将选中的内容复制到自己的 `assets`，移除模板的 `localPath`，可独立移动。

要求固定资源的模板直接用 `path` 指定资源目录。探索关、Sky Steps 和庭院使用 `.azure/manny/assets`。若该目录缺失，先[导入本机角色](../../projects/Core3CShowcase/README.md#本机资源)，再启动工程或创建副本。

`Project::load()` 检查字段、版本、挂载目录和启动场景路径。`loadStartupScene()` 解析场景并检查资源文件。场景资源可使用虚拟路径或相对场景文件的路径。缺失文件、重复挂载、未知挂载和越界路径产生异常及路径诊断。

`AzurePlayer --create-project <目录>` 要求目录为空，创建项目和 Sample 启动场景，并声明内置公开模型的虚拟资源引用。`--project <文件> --check-project` 验证配置及启动资源。运行项目时，启动场景提供渲染设置，命令行渲染参数覆盖其对应字段。`--scene <文件>` 提供独立场景运行入口。

## 线程与同步

World 与 RuntimeLifecycle 由主线程操作。延迟操作在帧边界执行，工作线程读取帧快照并写入各自的命令缓冲。

录制任务数量在一至五之间时，自适应入口在调用线程录制二级命令缓冲。较大批次通过工作池并行录制，调用线程同时参与。提交顺序由帧图确定，任务异常在任务完成后向调用线程传播。显式串行验收路径保留。

GPU 时间报告的 `cpuFrame` 分别记录帧槽等待、取图、提交、呈现和 CPU 整帧总时间。`attempts` 表示尝试帧数，`completedFrames` 表示完成帧数。等待与取图累计包含交换链重建前的重试，CPU 整帧累计包含已完成帧的更新、录制、截图等待和尺寸重建。窗口事件处理位于该计时区间之外。

`submission` 的绘制计数描述场景渲染器工作。黑洞三个全屏场景绘制均进入计数，宿主后处理与 HUD 的绘制具有独立职责。CPU 和 GPU 指标分别解释。

## 序列化与兼容

项目使用 JSON，整数版本 1 为当前契约。读取拒绝未知版本。启动资源支持 `.azscene` 场景和 `.azurelevel` 关卡，组件由反射注册表校验。

格式与兼容规则见 [反射与序列化](reflection.md)和 [资产与关卡](assets-levels.md)。

## 平台行为

Windows 使用 GLFW 与 Vulkan，Debug 启用 Validation。Release 发布目录包含 Player、渲染验收应用、运行库、着色器、公开资源、文档和许可证。Player 资源定位支持安装树迁移。Android 为 Deferred。

## 使用示例

在安装目录之外的工作目录运行以下命令，替换可执行文件路径。

```powershell
& 'D:/AzureEngine/bin/AzurePlayer.exe' --create-project './MyGame'
& 'D:/AzureEngine/bin/AzurePlayer.exe' --project './MyGame/project.azureproject' --check-project
& 'D:/AzureEngine/bin/AzurePlayer.exe' --project './MyGame/project.azureproject'
```

运行时测试可追加 `--scene-type character` 或 `--scene-type blackhole`。`--smoke-frames 30` 提供自动退出，`--gpu-timing --gpu-timing-output <新文件>` 输出性能记录。

## 诊断与排错

项目错误输出配置或资源路径。先使用 `--check-project` 核验项目，再用 `--check-resources` 核验引擎资源。运行期日志默认位于工作目录的 `captures/azureplayer.log.jsonl`。

Player 接受运行时命令。编辑命令使用 AzureRender 的编辑入口。加载失败时进程返回非零退出码，工具可据此判断结果。

## 验收与证据

契约测试注册为 `AzureEngine.Project`、`AzureEngine.RuntimeLifecycle` 与 `AzureEngine.PlayerCli`。现有 NullRHI 测试覆盖逐帧节点变换、隐藏、删除对绘制实例的影响，以及黑洞绘制计数。任务测试覆盖调用线程路径和异常传播。

Release 门禁包含隔离环境中的 Player 项目创建、目录移动、校验及三场景运行。阶段结果见 [G0 验收](../acceptance/g0/2026-10-03.md)。

## 参考来源

模块实现基于项目现有 `src/app/`、`src/ecs/`、`src/render/`、`src/rhi/` 与 `src/resources/`。JSON 使用已固定的 nlohmann/json，窗口使用已固定的 GLFW，GPU 后端沿用 Vulkan、VMA 与 OpenEXR。版本和许可证由安装清单及 `THIRD_PARTY_NOTICES.md` 记录。
