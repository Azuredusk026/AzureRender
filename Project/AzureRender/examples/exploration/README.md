# 探索项目的运行模块

`AzureExploration` 演示如何把项目策略接到共享角色与交互机制上。
模块入口为 [ExplorationModule.cpp](ExplorationModule.cpp)。
运行数据来自[探索项目](../../assets_public/exploration/project.azureproject)。
完成[本机角色导入](../../projects/Core3CShowcase/README.md#本机资源)后，主角和蓝色向导都使用 Manny。通关后按 E 进入 Sky Steps。
可玩模板位于[公共模板目录](../../assets_public/gameplay/project.azureproject)。

## 生命周期

应用装配在加载项目或关卡前调用 `application::systemCatalog()`。
该入口通过 `registerProjectSystems` 安装项目组件并登记 `exploration-policy` 工厂。
组件由[项目头文件](ExplorationComponents.hpp)声明。
同一进程的多个系统目录共用一次安装结果。

| 类型标识 | 项目类型 | 数据用途 |
| --- | --- | --- |
| `azure.collectible` | `exploration::Collectible` | 物品类别与收集状态 |
| `azure.door` | `exploration::Door` | 开门要求与开关状态 |
| `azure.checkpoint` | `exploration::Checkpoint` | 激活状态与重生位置 |
| `azure.task-state` | `exploration::TaskState` | 任务计数与进度 |

这四种类型都使用第一版存档。探索和平台跳跃关卡共用这些声明。
通用交互目标 `azure.interactable` 属于运行时。
项目在 `runtime.systems` 中选用该系统后，初始化负责安装交互策略。
已收集的物品和已开启的门退出目标筛选。
关闭时清除本实例的策略。

系统与世界在运行线程上读写。
`appendProjectObservations` 为验证请求采集任务、道具、门和检查点状态。
这些字段也供平台跳跃项目回放使用，读取时保持世界状态。

## 项目选择

新建场景显式声明空输入和空系统。
可玩模板声明移动、物理、动画、相机、策略和交互的执行顺序。
旧版项目省略 `runtime` 时，装配层读取构建时嵌入的探索配置。
修改探索项目的运行配置会触发 CMake 重新配置。

添加其他项目时，实现[项目入口](../../src/gameplay/ProjectModule.hpp)，在项目配置中选择系统。
根工程将 `AZURE_PROJECT_MODULE` 指向该模块，示例见[纯渲染装配](../render-only/ReviewRoot.cmake)。
应用的装配入口为 [ProjectRuntimeAssembly.cpp](../../src/app/ProjectRuntimeAssembly.cpp)。
共享系统及顺序约束见[运行系统装配](../../docs/runtime/system-composition.md)。

## 验证

`AzureEngine.Interaction` 检查四种组件的安装、序列化与交互筛选。
`AzureEngine.RenderOnlyProject` 检查纯渲染装配的系统和组件集合。
`AzureEngine.SystemComposition` 覆盖默认配置、空项目与独立项目系统。
`AzureEngine.Project` 验证模板复制、相对资源路径和创建失败的回滚。
独立 Player 的 `--create-project`、`--create-game` 与 `--check-project` 走相同的创建与加载路径。
