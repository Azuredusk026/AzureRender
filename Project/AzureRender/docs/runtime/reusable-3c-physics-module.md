# 通用第三人称操控与物理

## 工程入口

[第三人称物理游乐场](../../projects/Core3CShowcase/README.md)包含台阶路线和装卸区。首次运行先从本机 UE5 模板导入 Manny。
使用独立 Player 启动工程。
工程包含台阶、斜坡、窄门、立柱、高低台和可推动的箱体。
新工程可沿用项目系统、角色组件和动画图配置。

从引擎目录启动示例。

```powershell
& .\build\ninja-msvc-release\AzurePlayer.exe --project .\projects\Core3CShowcase\project.azureproject --resource-root .\build\ninja-msvc-release
```

## 模块与生命周期

| 模块 | 数据与职责 |
| --- | --- |
| `GameRuntime` | 持有输入、物理世界和固定步调度。 |
| `PhysicsWorld` | 持有 Jolt 场景、刚体和胶囊控制器。提供射线、球扫及支撑查询。 |
| `character-movement` | 把项目动作映射为相机相对速度和跳跃请求。 |
| `ThirdPersonCamera` | 根据目标、镜臂参数和球扫结果计算相机姿态。 |
| `locomotion` | 为使用传统步态配置的角色驱动状态与混合。 |
| `MovementBlackboard` | 按物理步发布相对支撑面的实速、方向、支撑法线和阶段。 |
| `PresentationRuntime` | 按实例维护动画时钟、足底约束和弹簧骨状态。 |

系统在宿主主线程运行。项目按角色移动、物理、动画和相机的顺序装配。
物理以每秒 60 个固定步推进。表现层采样姿态并提交渲染。
场景切换时，按新场景绑定实体和资源。实体句柄随场景版本管理。

## 场景与碰撞导入

在场景交换包中设置 `collisionImport.mode` 为 `staticMesh`。
使用 `includeLayers` 或 `includeRoots` 选定结构节点。
编辑器操作 `scene.collision-preview` 返回批量绑定清单。
使用相同选择执行 `scene.collision-apply`，并保存关卡。

动态刚体随同一交换包的节点组件导入。
在各节点声明 `azure.rigid-body` 第 3 版组件。
将 `dynamic` 设为 `true`，并配置盒、球或胶囊尺寸。
盒体尺寸由缩放与 `halfExtent` 共同确定。
动态刚体可用 `mass` 指定千克质量。零值由形状密度推导。

静态结构可以使用实际三角网格。
可移动结构使用支持的基本碰撞形状。
空间单位为米。角色实体由胶囊控制器拥有。
参数校验、事务和保存行为见[物理制作](physics-authoring.md)。

## 角色与跟随镜头

使用 `azure.character` 第 4 版配置半径、半高和中心偏移。
校准模型地面原点，再设置速度、加速、制动和坡度。
`stepHeight` 是胶囊主动上台阶的上限。
`inputProfile` 选择 `project.azureproject` 的动作配置。
将 `inertialMovement` 设为 `true`，启用惯性控制和移动黑板。
通过 `airControl` 与 `airBraking` 分别控制空中转向与松键减速。
通过 `mass` 和 `pushForce` 分别配置角色质量与推力上限。

添加 `azure.third-person-camera`，将 `target` 指向角色节点。
通过距离、俯仰、肩偏移及碰撞半径调整机位。
窄处用墙、横梁和立柱分别检查扫掠与镜臂恢复。
镜距恢复、视场增量和淡出参数见[移动与镜头](modern-movement-camera.md)。
系统装配举例见[运行系统装配](system-composition.md)。

## 动画、足底与弹簧骨

`azure.animator` 第 4 版通过 `asset` 引用动画图。
状态以 `clip` 引用模型中的片段索引。
步行和跑步使用原地片段。平移交由胶囊控制器。
第 6 版动画图使用 `speed` 驱动一维混合空间。
步态样本填写实测片段时长和参考速度。
用 `phase` 判断起跳，用 `grounded` 判断落地。
跨步采样时，图还可结合 `verticalSpeed` 识别上升段。

动画图的 `footPlant` 第 1 版配置双腿。
每条腿绑定大腿、小腿、踝和可选趾骨。
以骨骼局部坐标填写鞋底点，以归一化相位填写触地窗。
踝关节的轮廓点使用 `supportOffsets`，趾骨的轮廓点使用 `toeSupportOffsets`。
`soleClearance` 以米表示沿世界竖直方向计入的接触余量。
台阶立面需要另验摆动足，斜坡需要另验鞋底间隙。

`springBones` 第 1 版使用完整骨骼路径绑定骨链。
通过刚度、阻尼、惯性与重力配置摆动。
胶囊可绑定到身体骨骼，并通过分组限制作用范围。
场景重载及大位移时，求解器按配置重置。

示例的姿态与触地参数位于 [assets/manny.json](../../projects/Core3CShowcase/assets/manny.json)。
站立与行进分别计时，迈步时从行进状态的起始相位采样。
自然下落使用竖直速度门限，避免角色从出生点贴地时误播跳跃。
[步态与跳跃](../../projects/Core3CShowcase/README.md#步态与跳跃)说明走跑周期的对齐和跳跃片段的切换方式。
更换模型时，重配骨骼映射、支撑相位及鞋底点。
混合与独立实例契约见[第三人称动画](third-person-animation.md)。

### 落地与脚锁

Jolt 沿鞋底轮廓点向下查询可行走的静态地面。
接触相位、主探针的可达性以及支撑面与胶囊底的距离共同决定脚锁能否建立。
锁脚候选的支撑面与胶囊底相差须小于 9 厘米。
脚底需要下移超过 7 厘米时，脚锁和骨盆等待下一次可达接触。
向上的初始脚踝修正上限为 7 厘米。
接触相位取自动画图，物理接地和稳定支撑由角色控制器提供。

配置 `swingClearance` 后，摆动足按轮廓点的接触高度修正，抬升上限取自 `maximumLift`。
`landingTransfer` 使下降末段参与接触查询。
采样步长上限为 35 毫秒，下降速度须超过每秒 0.25 米。
探针长度取自 `probeDistance`，查询起点同时受胶囊底面及台阶高度约束。
ozz 对同一条腿链求解踝部目标位置和朝向。
腾空期间脚锁保持释放，落地屈膝高度由动作曲线控制。

回放时分别核对 `animatedSole`、`anchor`、`weight` 和 `swingLift`。
`anchor` 表示脚踝位置，`sole` 是标定点。
实际离地间隙需用蒙皮后的鞋底顶点和对应地面计算。

## C++ 查询与系统接入

自定义共享能力实现 `IRuntimeSystem`。
通过 `SystemRegistry::add()` 注册工厂，并在项目描述中选用。
应用侧按实体身份调用物理查询。查询结果消费于当前场景版本。

```cpp
const auto actual = context.physics.actualVelocity(actor);
const auto support = context.physics.groundVelocity(actor);
const auto motion = context.physics.movement(actor);
const bool grounded = context.physics.grounded(actor);
const auto hit = context.physics.sphereSweep(anchor, displacement, radius, actor);
```

球扫接收从起点指向目标的位移。命中比例沿该线段归一化。
实际速度包含接触解算。动画读取相对支撑面的水平速度。
更多字段见[物理输入](physics-input.md)。

## Lua 接入

使用 `azure.script` 绑定项目的动作策略。
通过 `self:pressed()` 读取动作按下沿。
通过 `self:grounded()` 与 `self:velocity()` 读取角色状态。
`self:set("azure.animator", "state", name)` 选择图中的命名状态。

游乐场由动画图管理速度混合和跳跃过渡。
站稳后按 Q 或 E，Lua 在 1.67 秒内连续调整朝向。移动和起跳都能中断转身。
相机与物理沿用项目装配的系统。
完整策略见[转身脚本](../../projects/Core3CShowcase/assets/turn.lua)。

## 资源与验证

Manny 的模型和基础动作来自 Epic Games 的 UE5 第三人称模板。[导入工具](../../tools/mannequin/prepare.py)在受管任务目录生成 `sources.json`。工程只记录资源引用、动作图和回放输入。

[两段实机回放](modern-movement-camera.md#实机对照)分别覆盖台阶、下落、转身和推箱。[采集记录](../../portfolio/evidence/gameplay/manny.json)保存播放器、关卡、输入、逐帧报告和成片的摘要。
