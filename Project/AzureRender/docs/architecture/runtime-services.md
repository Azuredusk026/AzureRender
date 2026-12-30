# 运行时会话服务

> 适用范围：`AzureRuntime`、项目系统、编辑器与 Player 宿主

## 生命周期

每个 [GameRuntime](../../src/runtime/GameRuntime.hpp) 持有独立的[服务注册表](../../src/runtime/RuntimeServiceRegistry.hpp)。
编写服务时引入 `runtime/IRuntimeService.hpp`，使用注册表时引入 `runtime/RuntimeServiceRegistry.hpp`。
这两个头文件可以独立使用，具体服务的头文件由装配方引入。

注册表在模拟线程上使用。实例按具体 C++ 类型查找。
空会话保留空表，固定步调度和渲染插值可独立运行。
[场景服务](scene-services.md)按实体和通道寻址，由脚本访问，随实体或场景失效。

| 操作 | 行为 |
| --- | --- |
| `mount<T>(args...)` | 构造并通知服务，成功后发布。重复类型抛出异常 |
| `ensure<T>()` | 返回已挂载实例，缺失时按默认构造函数挂载 |
| `find<T>()` | 只查询，缺失时返回空指针 |
| `get<T>()` | 获取必需实例，缺失时抛出异常 |
| `unmount<T>()` | 调度之外关闭并移除，缺失时返回 `false` |

项目系统通过 `context.services()` 操作本会话的实例。
挂载其他类型时已有引用保持有效。
使用方须在卸载或会话关闭前结束借用。

## 调度

1. 服务挂载时调用 `onMount`。已发布场景的会话同时通知新实例。
2. 切场景时清空插值，按挂载顺序调用 `onSceneChanged`，再通知各系统。
3. 每个固定步在保存前帧变换后调用 `onStepBegin`，随后执行输入和脚本回调。
4. 调用 `onSystemsBegin` 后按项目配置运行系统。最后调用 `onStepEnd`，再清理输入边沿。
5. 会话关闭时，先逆序关闭系统，再逆序卸载服务。服务的 `onUnmount` 保证无异常。

固定步和场景回调期间可以挂载服务。
每轮通知只遍历开始时已有的实例。新服务从下一轮通知参与。
递归调度、调度期间卸载、绑定变更中嵌套修改均抛出异常。
挂载通知失败时先调用 `onUnmount` 再传播异常，注册表保留原有实例。

## 领域服务

| 类型 | 启用条件与状态 |
| --- | --- |
| [PhysicsService](../../src/runtime/physics/PhysicsService.hpp) | 写入运动指令、订阅接触、获取物理世界或运行模拟时挂载。保存当前步指令和事件 |
| [CameraService](../../src/runtime/camera/CameraService.hpp) | 轨道、跟随、参考镜头或方向控制。保存控制器与前帧位姿。普通场景镜头由[相机注册表](camera-stack.md)解析 |
| [InteractionRuntime](../../src/runtime/InteractionRuntime.hpp) | 设置交互策略、监听或选取时挂载。存在物理世界时执行遮挡查询 |
| [SessionCalendar](../../src/runtime/SessionCalendar.hpp) | 固定日期时挂载。日期在会话内跨关卡有效。缺省读取系统时钟 |

[兼容入口](../../src/runtime/GameRuntimeServices.cpp)和类型化接口共用同一实例。
`context.physics` 支持已有运动采样与步进操作。
缺少物理服务时速度采样为零。需要完整接口时调用 `context.physics.get()`。
通过已有物理世界创建的独立系统上下文继续借用外部实例。

[物理世界](../../src/runtime/PhysicsWorld.cpp)按组件需求创建模拟后端。
设置资产解析器、读取空场景和验证形状可独立完成。
首次准备查询或步进时，刚体、角色或铰链触发 Jolt 世界和工作区分配。
替换场景时释放失效模拟，指纹相同的网格形状可复用。

[窗口宿主](../../src/app/AzureRenderApp.cpp)会设置网格解析器并订阅脚本事件。
这些请求显式启用物理和交互服务。空场景仍可省去 Jolt 模拟后端。
仅使用调度和插值的独立项目可以保持零个服务实例。

## 扩展与复验

扩展服务继承 [IRuntimeService](../../src/runtime/IRuntimeService.hpp)。
在项目系统初始化中挂载，在固定步中通过类型取得实例。
项目决定依赖的装配顺序，按依赖先后挂载。
以[生命周期测试](../../tests/runtime/RuntimeServiceTests.cpp)为例，两个服务可在不同阶段加入。

运行 `AzureRuntime.Services`、`AzureEngine.RenderOnlyProject` 和 `AzureEngine.SystemComposition`。
[验收记录](../acceptance/render-core/2026-12-29-engine-contracts.md)列出跨项目与宿主复验范围。
