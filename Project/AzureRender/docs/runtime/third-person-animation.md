# 独立动画与第三人称控制

> 文档类型：运行时说明
> 状态：生效
> 更新日期：2026-10-21
> 源码入口：`GltfLoader.*`、`AnimationStateMachine.*`、`GameRuntime.*`、`ThirdPersonCamera.hpp`

## 资源、姿态与录制

`LoadedAsset` 保存绑定骨架、原始顶点与动画片段。`sampleAnimationPose()` 从只读资源生成局部变换、世界矩阵和关节矩阵。每个实体独立保存状态、时间、淡化与 Morph 权重。

`NodeAnimationFrame` 通过节点身份关联实例。渲染准备阶段采样当前片段与前一片段，按局部位移、缩放和四元数混合。头部材质方向、透明排序与变形包围盒读取该实例的姿态。

原始顶点和索引由同一资源的实例共享。每个在途帧持有独立关节缓冲和蒙皮输出，实例通过关节偏移与顶点偏移读取分片。Compute 输出通过绑定 17 提供给主体、阴影和轮廓着色器。录制闭包保存已经准备好的派发参数，图调度建立存储写入到顶点读取的依赖。

各几何 Pass 使用同一投影矩阵。姿态准备、GPU 上传与包围盒计算完成后，录制阶段只读帧快照。容量不足产生诊断，关卡资源准备负责建立容量。

## 动画配置

`azure.animator` 使用版本 3。版本 1、2 存档通过迁移获得配置默认值。`locomotionProfile` 选择动画驱动的状态映射。

| 字段 | 作用 |
| --- | --- |
| `asset` | 动画状态图的资源引用 |
| `state`、`enabled` | 当前语义状态与启用状态 |
| `startTime` | 实体初始片段时间 |
| `locomotion` | 由角色实际速度驱动状态和速度混合 |
| `referenceSpeed` | 行走片段的参考速度，单位为米每秒 |
| `crossfade` | 状态淡化时长，默认 0.18 秒 |
| `morph0`、`morph1` | 实例 Morph 权重 |

状态图支持版本一和版本二。
`states` 指定片段索引与循环标记。
`initial` 指定初始状态，`transitions` 指定布尔条件。
过渡可配置 `blendSeconds`。

淡化时长按模拟时间推进，片段时钟按播放速率推进。混合期间的新状态请求排队，在当前淡化完成后衔接。暂停冻结状态与时钟，单步推进一个固定步。

## 速度混合配置

版本二状态图通过 `locomotion` 配置一维速度混合。
该对象使用版本一，实体须启用 `locomotion`。
角色物理系统提供相对地面支撑的实际水平速度。
混合状态由表现层按实体持有，场景重载时释放。

```json
{
  "schemaVersion": 2,
  "initial": "idle",
  "states": [{"name": "idle", "clip": 0}, {"name": "walk", "clip": 1}],
  "transitions": [],
  "locomotion": {
    "schemaVersion": 1,
    "smoothingSeconds": 0.12,
    "maximumCyclesPerSecond": 6,
    "samples": [
      {"clip": 0, "speed": 0, "duration": 2},
      {"clip": 1, "speed": 2, "duration": 1},
      {"clip": 2, "speed": 5, "duration": 0.5}
    ]
  }
}
```

| 字段 | 单位、范围与默认值 |
| --- | --- |
| `samples` | 两至八点，首点速度为零，片段编号唯一 |
| `speed` | 米每秒，严格递增，最大一百 |
| `duration` | 秒，范围为 0.01 至六百，须匹配实际片段 |
| `strideLength` | 可选，移动片段每完整周期的位移，单位米，范围 0.01 至 100 |
| `phaseOffset` | 归一化周期，范围为零至一，右端开区间，默认零 |
| `smoothingSeconds` | 秒，范围为零至十，默认 0.15 |
| `maximumCyclesPerSecond` | 周期每秒，大于零且不超过六十，默认六 |

相邻速度点线性计算目标权重，权重随时间指数平滑。
启停期间的新速度立即影响目标权重。
移动片段共享步态相位，步幅按片段权重加权求和。
每个移动片段可用 `strideLength` 声明实测步幅。
省略时采用该片段的速度与时长之积。

步幅按同侧脚连续两次落地之间的行进距离测量。
速度点决定混合比例，实际速度除以步幅得到步频。
静止片段禁止填写步幅。
静止片段保留独立时钟，零时间步冻结权重和时钟。

配置错误包含字段路径，采样时校验实际片段时长。
版本一状态图采用双片段过渡契约。
版本一声明 `locomotion` 或使用未知版本时拒绝加载。
原地混合的角色位移由物理系统持有。

`NodeAnimationFrame.samples` 保存带权片段列表。
统一姿态入口混合局部位移、缩放、旋转和形态键。
光栅、阴影与路径追踪共同消费该结果。
根运动、接触约束与专用启停层按所属项目另行验收。

公共 GPU 夹具为 `tools/native_render/locomotion_blend_lab.py`。
它验证三段动作混合、步态同步和双角色独立状态。
运行报告逐帧保存全部采样时间、权重和片段时长。
实景证据见[速度混合验收](../acceptance/nr/locomotion-blending.md)。

主角动作通过 `retarget_animation.py` 离线处理。工具读取 ufbx 0.17.1 的 30 Hz 采样，将世界绑定基底的旋转差映射到 Bip001，保留目标骨长，并将根水平位移配置为原地动作。导出记录动作来源哈希、映射、采样率、循环接缝与结果哈希。

蒙皮输入须包含有效、归一化的源权重。`unreal_export_source_skin.py` 使用兼容源资产版本的 Unreal 导出 FBX。导出命令启用渲染支持。`fbx_skin.c` 读取源顶点和骨骼影响。

`restore_skin_weights.py` 按位置、UV 与骨骼名称恢复权重。缺失或歧义匹配产生错误。恢复产物保存源数据与结果哈希，原素材保留在私有目录。

## 命名骨骼层

表达姿态从版本三起支持 `boneLayers`。
每层包含唯一的 `id`、`weight` 和骨骼增量 `bones`。
骨骼路径决定该层作用的关节。
层权重默认为 1，范围为零至一。

基础动作、顶层骨骼增量与命名骨骼层依次求值。
命名层按数组顺序叠加，重叠关节沿用该顺序。
层权重与实体的 `expressionWeight` 相乘，权重为零时关闭该层。
运行时骨骼修正在叠加完成后应用。

编辑器通过 `animation.expression.apply` 载入预设。
项目脚本通过 `azure.animator.expression` 设置表达姿态。
两种入口均通过骨架指纹和骨骼路径校验。
版本一和版本二的预设沿用各自字段。

## 眼骨凝视

表达姿态版本四可配置 `gaze`。
`targetModel` 是骨架模型空间中的三维目标点。
相机局部点先转到世界空间，再乘角色变换的逆矩阵。

`eyes` 绑定一个或两个独立分支上的眼骨。
`path` 使用骨架路径，眼骨采用分解的平移、旋转和缩放。
`localForward` 是眼骨局部空间中有限的非零前向向量。
`maxAngleDegrees` 是眼骨父空间中的转角上限，范围为 0 至 180 度。

凝视以表达姿态叠加后的眼骨位置和旋转为起点。
求出朝向目标的最短旋转后，先限角，再乘表达姿态权重。
目标距离在模型空间中小于等于 `1e-6` 时，保留该眼骨旋转。
运行时骨骼修正在凝视求解后应用。

```json
{
  "targetModel": [0.4, 0.35, 3.0],
  "eyes": [
    {"path": "mount/hinge/tip/left-eye", "localForward": [0, 0, 1], "maxAngleDegrees": 30},
    {"path": "mount/hinge/tip/right-eye", "localForward": [0, 0, 1], "maxAngleDegrees": 30}
  ]
}
```

Player 回放通过 `AZURE_RENDER_POSE_TRACE` 采集眼骨矩阵和局部旋转。
`--runtime-report` 记录同帧相机位置及朝向。
[回放脚本](../../tools/test_eye_gaze_player.py)用这两份数据核验双眼对准与限角。
原有预设按版本一、二、三依次回放。

## 命名片段层

动画图版本五使用 `clipLayers` 声明一至四条命名片段层。基础状态图与这些片段层共同生成实体姿态。
每层通过唯一的 `id` 标识，`clip` 指定同一模型中的片段，`bones` 列出以斜杠分隔的骨骼路径。遮罩选择局部平移、旋转与缩放，子骨骼仍沿父链继承变换。
可选字段 `weight`、`rate` 和 `loop` 默认为 1、1 和开启。权重范围为零至一，速率为非负数。权重为零的层保留时钟，速率为零的层定格。

`blendMode` 可取 `override` 或 `additive`，默认采用覆盖混合。
叠加层从同一片段的 `referenceSeconds` 读取参考姿态，默认取片段起点。
参考时间以片段起点为零，范围包含片段终点。

叠加层将采样相对参考帧的加权平移和缩放偏移加到当前局部姿态。
随后在当前局部坐标中合成加权旋转差。
片段循环独立于参考帧的取样。

层时钟按固定步使用各自速率，默认沿当前相位推进。
可选字段 `restartOn` 接受基础状态名数组。状态名须已声明且互不重复。
实际进入指定状态时，该层从零相位开始取样。

排队切换在真正进入目标状态时重启该层。帧内重启后，只计入该帧剩余的墙钟时间。
重复选择当前状态保留层相位。整体暂停使用零时间步。
关卡重开按实体起始时间初始化各层。

渲染依次采样基础片段和声明的局部骨骼层，再处理表达姿态与运行时骨修正。
Player 和编辑器骨架预览使用这一采样顺序。

统一房间的 `room-character-motion.json` 使用项目自有骨架。
进入 `reach-window` 或 `draw-window-shut` 时，左臂层从片段起点采样。
呼吸层在开关窗期间持续叠加胸和头部的局部旋转。

正式 Player 在 76 帧和 120 帧的开关间隔下核对两次关窗入态。每次椅窗动作在角色入态后第 14 帧触发。同场核对头部回望、呼吸、默认杯与已购杯切换，以及现有购买记录和余额。[合并回放收据](../acceptance/npr-room/evidence/2026-12-04/room-close-layer-player-l2.json)

当前房间角色的 15 个关节用于身体动画和头部回望。头部网格包含 24 个顶点。眼骨凝视验收需要项目自有角色提供可独立变形的眼球几何和眼骨绑定。

[房间入态重启回放](../acceptance/npr-room/evidence/2026-12-04/room-layer-entry-restart-l2.json)记录逐帧姿态、椅窗时序和资源释放。
[统一房间片段层 L1 收据](../acceptance/npr-room/evidence/2026-12-03/room-masked-clip-layer-l1.json) 记录正式关卡的运行时采样、模型遮罩检查和受影响的编辑器编译目标。
[统一房间叠加层 L1 收据](../acceptance/npr-room/evidence/2026-12-03/room-additive-clip-layer-l1.json) 记录开关窗时的呼吸层相位和参考帧夹具。
[片段层重启 L1 收据](../acceptance/npr-room/evidence/2026-12-03/animation-layer-restart-l1.json)记录机务员、阀门和双层时钟的定向验收。

独立 Player 回放读取编辑器保存的机务员关卡。
首次开阀、重入和冷开后的开阀姿态在首个取样步一致。
旁层的取样时钟从零连续推进至 3.617 秒。
公开 Room 的 94 帧同时核对左臂覆盖与胸部呼吸叠加。
[片段层重启 L2 收据](../acceptance/npr-room/evidence/2026-12-03/animation-layer-restart-l2.json)记录实际程序、姿态、输入摘要和缓存占用。

## 角色与相机

`azure.character` 使用版本 4，配置步行速度、冲刺倍率、加减速与转向。胶囊、中心偏移、坡度和台阶参数由角色组件保存。`controlled` 选择玩家输入驱动，`forwardYaw` 声明模型正向。`inputProfile` 选择项目的动作映射。

胶囊中心为实体位置加 `centerOffset`。公开角色的脚尖沿局部 −Z，`forwardYaw=180`。本机主角沿局部 +Z，`forwardYaw=0`。角色按模型脚底坐标放置。

公开项目步行速度为 2 米每秒，左右 Shift 的冲刺速度为 5 米每秒。`sprintMultiplier` 默认 2.5，范围为 1 至 4。冲刺使用 Walking 片段，播放节奏按真实速度适配。

输入按相机水平朝向转换，斜向运动归一化。实际物理速度驱动状态与播放速率。固定步长为 1/60 秒，渲染位置和角度在相邻模拟姿态间插值。暂停显示当前模拟姿态。

离地宽限与跳跃输入缓冲默认各为 100 毫秒。
两种输入模式共用一次按下沿的消费规则。
支撑速度、坡道与台阶见[胶囊与移动](physics-input.md#胶囊与移动)。

`azure.third-person-camera` 配置跟随目标、距离范围、肩偏移、目标高度、俯仰、灵敏度、碰撞半径与响应速度。组件存档校验距离与俯仰的交叉范围。

相机球体扫掠排除角色自身和触发器。静态碰撞网格的正面和背面均可缩短镜距。交互视线使用正面扫掠。

[相机](../../src/runtime/ThirdPersonCamera.hpp)按镜臂球扫的安全比例确定候选镜距。
平移与转向共用一次运动估算，预留接触前的收缩距离。
后续采样无法再缩短镜距时结束预扫，每步至多预扫 16 次。
前一眼点与当前目标通视时，收缩和恢复按速度限制移动。

镜臂投射参考 Godot 4.4 的 [SpringArm3D](https://github.com/godotengine/godot/blob/4c311cbee68c0b66ff8ebb8b0defdd9979dd2a41/scene/3d/physics/spring_arm_3d.cpp)。
指数跟随对照 Daniel Holden 的[阻尼函数](https://github.com/orangeduck/Motion-Matching/blob/57b7250e0d34a4e456a34d47e24c2f05fdcc711e/spring.h)。
相机用每秒响应率控制衰减，角色移动采用加速度和转速上限。

眼点移动和当帧视线均通过球扫检查。
路径受阻时，相机向目标退让。

前一眼点与当前目标之间已有遮挡时，径向球扫直接确定眼点。
目标删除时释放跟随状态，关卡提交时重建目标与插值。

[遮挡恢复与三入口验收](../acceptance/p6/evidence/2026-11-28/camera-occlusion-mainline.json)记录庭院、窄通道、坡面和平顶台阶。

### 庭院回放的镜头验收

[回放校验器](../../tools/verify_third_person_grounding.py)使用 430 帧的角色和相机世界坐标。
角色组件提供胶囊的半径、圆柱半高和中心偏移。
字段缺省时按组件默认值分别取 0.3、0.6 和 0 米。

第 191 至 210 帧须出现遮挡。
遮挡帧中最短镜距须比第 190 帧缩短超过 0.1 米。
此时镜距须小于胶囊半径加 0.15 米。
第 231 帧须解除遮挡，镜距须大于 5.35 米。

相邻帧按角色与眼点的相对位移做连续检查。
每段取眼点到胶囊轴段的最短距离，再减去半径。
净距允许 0.1 毫米的浮点误差。
[离线测试](../../tools/test_grounding_camera.py)覆盖帧间穿入、形状参数、遮挡和恢复。

## 操作与验收入口

WASD 移动，左右 Shift 冲刺，Space 跳跃。鼠标旋转相机，滚轮调整距离。Esc 释放游戏视口和鼠标，点击视口获取焦点。

界面控件、文本输入与编辑器面板按焦点接收输入。失焦清理按键和鼠标增量。暂停清理按住状态，重开保留焦点并清理按键。

球扫检查使用 60 Hz 固定步长回放和对应的命令记录。
验证器检查采样参数和运行报告中的模拟步数，以及从 1 开始的连续整数帧号。
以相邻模拟步的眼点作为球扫端点，可以保留避障时的中间位置。

[球扫采样验收](../acceptance/p6/evidence/2026-11-28/camera-sweep-cadence-mainline.json)记录六组回放与无效输入检查。

庭院从 `assets_public/third_person/game/project.azureproject` 启动。[导入本机 Manny](../../projects/Core3CShowcase/README.md#本机资源)后，白色主角采样移动和跳跃动作，蓝色向导独立采样待机动作。两者共用骨骼映射，各自持有播放时钟。

![庭院里的主角与蓝色向导](../../portfolio/images/gameplay/courtyard_1920x1080.png)

下列命令可创建一份独立庭院，并运行多实例动画、角色移动和蒙皮回归。

```powershell
python -B tools/create_third_person_project.py --output "D:/Games/My Courtyard"
python tools/test_independent_animation_gpu.py --executable build/ninja-msvc-release/AzurePlayer.exe
python tools/test_third_person_player.py --executable build/ninja-msvc-release/AzurePlayer.exe
ctest --test-dir build/ninja-msvc-debug -R "ThirdPerson|AnimationPose|AnimationRetarget|SourceSkinRestore" --output-on-failure
```

`--game-actions` 读取按帧排序的按键、焦点与相机输入，交给生产控制器执行。`--runtime-report` 保存角色位置、动画、相机、固定步和回放结果。GPU 验收比较多实例、不同资源、时钟偏移、Morph、轮廓以及 CPU 和 Compute 输出，并检查 Validation 与退出释放。

[双面球扫回归](../acceptance/p6/evidence/2026-11-26/camera-backface-main.json)记录合成网格、公共庭院和实际安装程序。
