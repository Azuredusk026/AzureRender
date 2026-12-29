# 角色移动、推箱与跟随镜头

工程接入方式见[第三人称操控与物理](reusable-3c-physics-module.md)。
验收基线为 `a132470` 的游乐场与第三人称回归夹具。

## 每步的数据流

系统在主线程按每秒 60 个固定步推进。
每个角色独占移动历史，每台镜头独占阻尼历史。
场景切换时清空角色历史并重新绑定跟随目标。
角色瞬移时重建接触并重置运动计时器。
角色组件移除或控制模式切换后，下次物理同步会清除黑板。

| 模块 | 输入与职责 | 输出 |
| --- | --- | --- |
| `CharacterMovementSystem` | 按输入配置解析相机相对方向、冲刺和跳跃按下沿。 | 期望水平速度与跳跃请求。 |
| 移动求解器 | 纯函数读取意图、上一步支撑、速度和计时器。 | 胶囊目标速度、转向量和计时器。 |
| `PhysicsWorld` | 调用 Jolt 求解碰撞、台阶、支撑和动态接触。 | 实际位移、移动阶段与移动黑板。 |
| 动画树 | 每步读取角色的移动黑板。项目图配置片段和过渡。 | 姿态、步态相位和接触窗。 |
| `ThirdPersonCamera` | 读取跟随目标、实速和球扫结果。 | 机位、视场角和目标可见度。 |

显式脚本移动保留 `GameRuntime::move` 的优先级与速度语义。
共享输入系统只提交尚未指定的移动意图。
动画与镜头读取同一步的物理结果，角色位移由胶囊统一写回。

## 移动阶段与支撑

| 阶段 | 判定与响应 |
| --- | --- |
| `Grounded` | 可行走表面提供支撑。相对支撑面加速、制动或折返。 |
| `JumpTakeoff` | 本步消费跳跃请求，继承支撑速度并关闭向下吸附。 |
| `Airborne` | 离地后保留水平惯性。按空控系数限制水平加速度。 |
| `Landing` | 从无有效支撑转为可行走支撑。记录接触前的相对下落速度。 |
| `SlopeSlide` | Jolt 报告陡坡接触。保留沿坡重力分量，限制向上攀爬。 |

折返先消除逆向速度，再用本步余时加速。
移动平台速度在世界坐标与相对坐标间只换算一次。
惯性角色在可行走坡面完全刹停后，静摩擦抵消沿坡重力。
法向载荷和支撑体运动继续生效。移动、起跳或失去支撑后恢复完整重力。
墙面接触和陡坡均不能刷新离地宽限期。
首步已有支撑时进入地面阶段。悬空出生会产生一次落地。

跳跃按下沿开启缓冲窗，离开可行走表面开启宽限窗。
两者独立计时，零时长仍允许当前步的有效输入。
成功起跳时清空两窗，恢复支撑后才重新授予跳跃资格。
落地前按下的有效请求在下一次移动求解时消费。

## 移动黑板与跨步事件

设置 `azure.character.inertialMovement` 启用惯性控制。
物理步完成后，角色获得瞬态组件 `game::MovementBlackboard`。
`PhysicsWorld::movement(entity)` 另提供带计数的值快照。
实体缺失或首步尚未完成时返回空值。
快照携带步号、阶段、相对速度、竖直速度、加速度和转向角差。
另存支撑法线、支撑速度、着地冲击速度与起落事件序号。

起跳和落地阶段各持续一个固定步。
事件序号按角色累计，跨多个固定步时仍能识别起落沿。
第 6 版动画图读取当前阶段，用实际水平速度驱动步态。
图中使用支撑状态和竖直速度覆盖跨步采样。
需要统计全部起落的调用方可读取 `takeoffs` 和 `landings`。
序号基准随角色实例和场景版本重建。

| 动画参数 | 物理含义 |
| --- | --- |
| `speed`、`verticalSpeed` | 相对支撑面的水平速率和竖直速度，单位为米每秒。 |
| `forwardSpeed`、`strafe` | 沿角色前方和侧向的有符号速度分量。 |
| `direction`、`acceleration` | 相对角色朝向的角度和水平加速度大小。 |
| `grounded`、`slopeCosine` | 可行走支撑标志和接触法线的竖直分量。 |
| `phase` | 地面、起跳、腾空、落地和滑坡依次为 0 至 4。 |

## 动态接触与配置

角色质量和推力上限交给 Jolt 的 `CharacterVirtual`。
动态刚体可指定质量，惯量由形状和质量决定。
接触点法向冲量由求解器按相对运动和有效质量计算。
每次接触的冲量上限为推力乘以步长。
同一次接触仅由物理求解器施力，项目脚本只读取结果。

| 组件字段 | 单位与范围 | 默认值 |
| --- | --- | --- |
| `jumpBufferSeconds`、`coyoteSeconds` | 各 0 至 0.5 秒 | 各 0.1 秒 |
| `airControl`、`airBraking` | 各 0 至 1 | 各 1 |
| `reversalRatio` | 0.1 至 10 | 1，基准为地面加速度 |
| 角色的 `mass`、`pushForce` | 1 至 1000 千克、0 至 10000 牛 | 70 千克、100 牛 |
| 动态刚体的 `mass` | 0 至 100000 千克 | 0 表示按形状密度推导 |
| `recoveryResponse`、`fovResponse` | 每秒 0 至 100 | 0 表示沿用跟随响应 |
| `shoulderResponse` | 每秒 0 至 100 | 0 表示直接跟随肩偏 |
| `sprintFov` | 0 至 30 度 | 0 度 |
| `fadeNear`、`fadeFar` | 各 0 至 5 米 | 均为 0 时关闭 |

角色、刚体和跟随相机分别使用第 4、3 和 1 版组件。
可选字段通过组件反射校验，省略字段时沿用默认值。
非有限值、超界值及颠倒的淡出区间在加载时报告。
角色、镜头与刚体参数分别归所属组件。
项目通过场景数据选择空控、推力与镜头风格。

## 镜头碰撞与近身淡出

目标跟随、肩偏、视场角和镜臂恢复各自按时间阻尼。
用相对支撑面的水平速度计算视场增量，输出端统一转弧度。
球扫同时约束目标至镜头的视线和相邻帧镜头路径。
碰撞时立即截短可用镜臂，脱离遮挡后按恢复响应放长。

缩放下限约束用户期望距离，实际安全距离由可用空间决定。
优先寻找位于胶囊外且无遮挡的机位。
空间受限时按镜头到胶囊表面的净距平滑淡出跟随目标。
渲染插值时同步检查视线、胶囊净距与可见度。

`GameCameraSelection` 传递目标节点和可见度。
宿主仅在跟随视图生效时写入 `SceneFrameData`。
渲染器在本视图的实例快照中乘入节点透明度。
共享姿态、材质、场景文档和其他视图保持独立。

## 关键取舍与源码

| 问题与根因 | 实现与取舍 | 源码 |
| --- | --- | --- |
| 站在移动平台上时，世界速度包含平台位移。 | 以支撑面为参照求步态，在写入胶囊时合成世界速度。 | `src/runtime/physics/CharacterMotor.hpp`、`src/runtime/PhysicsWorld.cpp` |
| 碰墙时，期望速度会高于实际前进速度。 | 黑板用碰撞解算后的位移计算速度。动画图按实速混合。 | `src/gameplay/MovementBlackboard.hpp`、`src/runtime/MovementAnimationBinding.hpp` |
| 贴柱绕看时，镜臂缩短会改变沿柱边扫掠的角度。 | 将肩偏投影到新朝向。镜臂长度仅参与碰撞恢复。 | `src/runtime/ThirdPersonCamera.hpp` |
| 近身镜头可能只看到背部。 | 按镜头到胶囊的净距计算权重，在本视图中乘入透明度。 | `src/runtime/GameRuntime.cpp`、`src/scenes/CharacterSceneRenderer.cpp` |

## 验收方法

1. 纯函数测试覆盖计时边界、单次起跳、折返过零与空控。
2. 物理夹具覆盖移动平台、陡坡、撞墙、台阶及轻重箱。
   同形箱体使用相同入射速度，核对速度变化和冲量上限。
3. 以不同渲染帧率回放同一输入，核对固定步轨迹与起落序号。
   分别检查角色重建、跳帧和暂停恢复。
4. 拐角、窄门和贴墙夹具检查相邻镜头扫掠及插值视线。
   记录镜臂净距、恢复时间、视场角与淡出权重。
5. 在游乐场和独立夹具验证项目复用。
   保存同机位画面、输入回放、CPU 与 GPU 帧耗和卸载记录。
   对照既有第三人称、物理、动画与反射回归结果。

## 实机对照

两段回放使用同一套 Manny 和同一个交付版 AzurePlayer。打开[游乐场工程](../../projects/Core3CShowcase/README.md#验收回放)可按原输入复验。采集尺寸为 1920 × 1080，步长为 1/60 秒。

| 本机录像 | 帧数 | 观察重点 |
| --- | ---: | --- |
| `04_manny_workshop.mp4` | 766 | 走上台阶、穿过门框、跳下高台，落地后向左转身 |
| `04_manny_loading_bay.mp4` | 490 | 推箱后跳跃，停稳后分别向左、向右转身 |

[装卸区截图](../../portfolio/images/gameplay/loading_bay_1920x1080.png)中，橙色箱子 `box-a` 的质量为 30 千克。取回放首尾两帧的 X、Z 坐标，算得水平位移 3.0728 米。两张地图都在着地状态结束。脚本执行与画面提交错误均为零。

录像和 `04_manny.json` 位于本机的 `FINAL_LAUNCH/demos`。[采集摘要](../../portfolio/evidence/gameplay/manny.json)记录回放帧数、状态与片段编号。

## 可拓展文章题材

- **立柱边缘的镜头抖动**。固定输入，绘制肩偏、扫掠比例与镜臂长度曲线。
  用 `tests/ModernMovementChecks.hpp` 的擦边夹具复现周期性回缩。
- **角色控制器与移动平台**。分解平台速度、实测位移与步态速度。
  在 30、60 和 120 帧采样下复验同一条固定步轨迹。
- **推箱的质量与冲量**。固定箱体尺寸和输入，分别改变质量和推力。
  记录接触开始、角色松键和箱体停稳时的位置。

## 设计依据

- [虚幻引擎角色移动组件](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Engine/UCharacterMovementComponent?application_version=5.8)区分空控与地面制动。
  [Mover](https://dev.epicgames.com/documentation/unreal-engine/mover-features-and-concepts-in-unreal-engine?lang=en-US)区分输入、运动模式和状态快照。
- [Unity 角色控制器](https://docs.unity.cn/Packages/com.unity.charactercontroller@1.2/manual/get-started-implementation-overview.html)将速度策略与控制器更新分开。
  [Cinemachine 跟随镜头](https://docs.unity3d.com/Packages/com.unity.cinemachine@3.1/manual/CinemachineThirdPersonFollow.html)分别控制肩偏和碰撞恢复。
- [Jolt 5.6.0 的角色接触解算](https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Jolt/Physics/Character/CharacterVirtual.cpp#L704-L744)提供推力限制。
  项目直接使用已链接的 Jolt 接口。
