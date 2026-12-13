# 物理、输入与固定步长

> 文档类型：运行时说明
> 状态：生效
> 更新日期：2026-10-21
> 适用范围：Windows Player 运行时
> 源码入口：`src/runtime/PhysicsWorld.*`、`InputActions.hpp`、`GameRuntime.*`
> 关联测试：`PhysicsInputTests.cpp`、`test_physics_player.py`

## 职责与使用场景

PhysicsWorld 使用 Jolt 5.6.0 管理盒状刚体、胶囊角色、射线和触发器。InputActions 提供动作绑定、按住与按下沿。GameRuntime 将项目运行时按 60 Hz 推进并生成渲染所需变换。

## 数据与所有权

PhysicsWorld 持有独立 PhysicsSystem、临时分配器和任务系统，刚体与角色关联实体和节点身份。关卡版本变化重建物理状态，删除实体清除关联物理对象。关闭时先释放角色与刚体，再释放 PhysicsSystem。

## 生命周期与时序

固定步长为 1/60 秒。帧时间最多累计 0.25 秒，每帧最多推进 15 步。暂停清空累计时间，单步推进一次固定步。

每步先运行延迟操作与 World 系统，再更新角色、Jolt 刚体和触发事件，最后清空动作按下沿。动态物理变换写回 World，Player 随后生成只读场景快照。

## 接口契约

`azure.rigid-body` 声明盒体半尺寸、动态标记和触发器标记。`azure.character` 声明速度、跳跃、胶囊尺寸与控制参数。刚体与角色在单个实体上互斥，尺寸须为有限正数。

静态体读取 World 的位置、旋转和缩放。动态体写回位置与旋转。胶囊中心使用实体位置加 `centerOffset`。

`raycast()` 的第二个参数为射线位移，结果包含实体与比例。`sphereSweep()` 使用半径执行形状扫掠，并支持排除跟随角色与触发器。

### 胶囊与移动

[物理世界](../../src/runtime/PhysicsWorld.cpp)以胶囊底端作为虚拟角色的局部原点。
底端高度等于实体高度加 `centerOffset`，再减去 `halfHeight + radius`。
Jolt 通过 `mShapeOffset` 把碰撞体中心上移到配置位置。
支撑平面位于底端上方一个半径处，碰撞余量由 Jolt 管理。

外层胶囊负责行走，内层运动体用于刚体接触和触发查询。
内层半径和半高各取外层的 90%，两者同心。
接触监听器在新增和持续接触时读取推力上限。
上限为零时，接触对象仅参与碰撞约束和支撑。

[移动控制](../../src/runtime/physics/CharacterMotor.hpp)给出水平意图和起跳信号。
脚本指定的水平速度直接参与求解，惯性输入按角色配置转向和变速。
接地时采用支撑速度，空中沿用竖直速度，起跳按角色配置赋速。
每步叠加一次世界重力，再由 `ExtendedUpdate` 处理陡坡、台阶与贴地。

### 角色速度观测

`velocity()` 返回角色控制器的积分速度。
控制器使用该速度的竖直分量衔接空中运动。
`actualVelocity()` 返回最近物理步的实际位移速度。
两种观测均使用世界坐标，单位为米每秒。

实际速度在角色碰撞和台阶处理后采样。
该采样包含接触解算产生的真实移动。
外部变换校正发生在采样起点之前。
瞬时传送距离因此属于位置校正。

角色初建时，速度观测从首个物理步开始。
暂停期间保留最近完成的采样。
单步操作产生一次新的采样。
关卡替换在首个物理步重建采样状态。

删除角色后，下一物理步释放对应采样。
查询尚未创建或已释放的角色时返回零向量。
运动动画读取实际速度，并减去接地平台速度。
平台承载与碰墙阻挡由同一观测契约处理。

### 触发与输入

触发器使用 Jolt 窄相位形状重叠查询，事件携带触发实体、另一实体和进入标记。离开或删除生成退出事件。

探索应用默认绑定 W/A/S/D、Space、E、R 与左右 Shift。`bind()` 替换动作的全部绑定，`bindAdditional()` 增加按键。任一绑定按住时动作有效，两键均释放后结束。

`pressed()` 在首个固定步消费，重复按键保持一个按下沿。窗口失焦清除按键，编辑器按视口焦点采集输入。普通暂停清除按住状态，单步可消费新的按下沿。关卡重开清除按键并保留焦点状态。

左右 Shift 使用键值 340、344，共用 `sprint` 动作。实体目标速度为 `speed*sprintMultiplier`。Shift 单独按住时角色保持静止，松开后按控制器参数回到步行速度。

键盘轮询与窗口回调读取项目配置的键集合。回放通过 `GameplayKeys.hpp` 校验合法物理键码。配置支持箭头键与其他合法按键。角色实际物理速度驱动动画速率。

探索关卡使用 E 交互与 R 重开，规则见[第三人称探索关卡](exploration-gameplay.md)。

相机相对移动、加减速、转向、插值、台阶与跳跃窗口见[独立动画与第三人称控制](third-person-animation.md)。

## 线程与同步

当前 PhysicsSystem 使用 Jolt 的单线程任务执行器，World 修改与事件交付在主线程。Jolt 临时分配器为 16 MiB，世界容量为 4096 刚体，容量错误产生诊断。

## 序列化与兼容

刚体与变换使用版本 1 反射存档，角色使用版本 4。`sprintMultiplier` 默认 2.5，有效范围为 1 至 4。版本 1、2 角色存档通过迁移取得该默认值。关卡组件在加载时校验，Jolt 内部句柄属于当前运行。

`inputProfile` 选择项目配置中的动作映射。版本 3 存档迁移为 `default` 配置名。输入重绑定先校验完整候选，再释放按键状态。装配和检视项目见[运行系统装配](system-composition.md)。

## 平台行为

Windows 通过 GLFW 采集输入，Player 项目运行接入 GameRuntime。渲染验收宿主保留其确定性相机与捕获时序。Android 为 Deferred。

## 使用示例

在关卡节点的组件对象中加入 `azure.character` 存档，设置 `speed` 与 `jumpSpeed`。地板节点加入 `azure.rigid-body`，`dynamic` 为 false，并通过 `halfExtent` 指定尺寸。

Player 启动后使用 W/A/S/D 移动，空格跳跃，P 暂停或恢复，O 在暂停时单步。`--runtime-report` 输出最终节点、固定步次数和模拟总时间。

## 诊断与排错

按模型脚底放置实体，并设置 `centerOffset` 使胶囊覆盖身体。碰撞体尺寸错误检查组件范围，物理容量错误检查关卡对象数量。

## 验收与证据

PhysicsInput 覆盖角色、查询、触发器、删除、暂停、单步、焦点与不同分帧下的固定步一致性。PhysicsPlayer 通过 Vulkan 检查实际关卡落地。

## 参考来源

[Jolt Physics 5.6.0](https://github.com/jrouwe/JoltPhysics/tree/v5.6.0) 通过 vcpkg 固定基线安装，协议为 MIT。适配使用公开的 PhysicsSystem、CharacterVirtual、过滤表和窄相位查询 API。

上游提交为 `e77f175`。
[碰撞体示例](https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Samples/Tests/Character/CharacterBaseTest.cpp)给出胶囊定位和内层比例。
[控制器示例](https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Samples/Tests/Character/CharacterVirtualTest.cpp)说明平台速度和接触策略。
[扩展更新](https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Jolt/Physics/Character/CharacterVirtual.cpp#L1796)负责原生接触求解。

[回归夹具](../../tests/ModernMovementChecks.hpp)覆盖脚底原点与中心原点。
对齐两种输入模式的 90 步跳跃轨迹，并核对落地和传送复位。

调用顺序参考 `HelloWorld/HelloWorld.cpp` 与 `Samples/Tests/Character/CharacterVirtualTest.cpp`，本地代码为接口封装。

## 碰撞形状装配

物理系统在每次关卡修订的首个固定步校验三角网格。刚体装配使用该次校验得到的形状。下次修订重新解析网格并新建物理世界。环境变量 `AZURERENDER_REUSE_VALIDATED_PHYSICS_SHAPES=0` 可关闭本次固定步内的复用。

[主线回放收据](../acceptance/p6/evidence/2026-11-26/collision-shape-reopen.json)

## 静态网格形状缓存

每次关卡修订校验时读取实时三角网格。引用、缩放和网格数据完全匹配时，共用已校验的不可变形状。缓存保留最近一次校验中最多 32 项，几何容量上限为 262144 个三角形。将环境变量 `AZURERENDER_REUSE_COLLISION_MESH_SHAPES` 设为 `0` 可关闭跨修订复用。

[主线回放收据](../acceptance/p6/evidence/2026-11-26/level-document-and-mesh-cache.json)
