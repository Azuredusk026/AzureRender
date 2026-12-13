# 物理、第三人称与动作底层收敛及现成库替换评估

2026 年 12 月 13 日，源码基线 `d69ea82`。架构顾问与用户已于 16:55 批准本案。
建议由 Jolt 统一角色碰撞，由 ozz-animation 统一骨骼求值。
状态选择、事件和时间轴归一张数据驱动图。先用迁移样本验证精度与成本。

## 实施记录

本机 CMake 为 3.31.6。覆盖端口锁定上游提交 `744eb9d99f606eda849acb0b1204f7a3dc20bca1`。
[端口](../../cmake/vcpkg-overlays/ozz-animation/portfile.cmake)生成静态库并沿用项目运行库。
发行配置的动画库和基础库分别为 2,929,020 与 1,194,348 字节。
这些文件的大小仅表示链接输入。安装规则随包保留 MIT 许可。
离线库为 12,503,668 字节，只有 [AzureOzzBake](../../tools/animation/README.md) 链接它。

[图导入](../../src/animation/AnimationGraph.cpp)将旧状态边编译到统一图。
[姿态合成](../../src/animation/AnimationBlend.cpp)用 ozz 四元数运算和 `BlendingJob` 计算图层。
播放器仍解释 glTF 的插值方式。离线工具通过 `SamplingJob` 和 `LocalToModelJob` 检查压缩保真度。
按信使、学徒、工装角色顺序，片段 0 的模型矩阵最大绝对误差为 0.000937253、0.000675237、0.000937253。
三者均超过 0.00001，工具拒绝写出。该批次验收范围为离线归档。
烘焙工具将完整关键时刻交给 `AnimationBuilder`。
误差报告记录最坏时刻、源节点、矩阵行列和两端数值。
单位缩放的静态姿态测得 0.00004317。
缩放为 0.01 的静态夹具测得 0.00000214，归档写出成功。

Jolt 移动与相机提交为 `966d023`。双原点起跳、物理输入、第三人称、动画图与打断连续性测试通过。
相机验收采用 `7dd20b7` 的遮挡回缩、连续净距与恢复判据。
关卡复用提交为 `ebc2922`。批次 6076 在恢复足底基线后完成 17 项回归。

### 足底候选验收

[本机证据](../../build/runs/20261213-172338-ozz-foot-plant-b93f29/foot-qualification.md)记录原动作、候选和隔离补丁。
信使第 244、250、253 帧的足底权重为零。关闭足底处理后，膝关节位置保持一致。
原片段屈膝平面朝外，右膝外摆角为 56.65、44.31、44.06 度。
按角色前向校正动作后，三帧外摆角为 0.01、1.61、1.62 度。

批次 6072 和 6073 的坡道与平台回放通过。角色全序列按每帧每只脚分别检查。
信使第 126 帧左鞋在第三阶的净距从 +2.50 毫米降至 −112.63 毫米。
第 117 帧右鞋也超出允许穿插范围。学徒 490 帧最小净距为 −1.224 毫米。
两模型来自不同程序摘要，正式验收须使用同一程序复测。

该次候选足底生产代码为 686 个非空行。七文件基线为 1,597 个非空行。

### 踏面接触复验

踏面查询使用鞋底标记的水平位置。余量沿世界竖向计入目标高度。
批次 6116 的信使第 126 帧左鞋净距为 +4.43 毫米。
信使 216 帧的最小净距为 +0.97 毫米。
学徒批次 6104 验证 490 帧，最小净距为 −0.48 毫米。

坡道和平台金标见批次 6106、6107。
足底回归见批次 6102。鞋底顶点和边线的量测在工具侧执行。
[足底实现](../../src/runtime/RuntimeFootPlant.cpp)的同口径统计见足底生产范围。
行数包含数据校验、锁脚、观测和 ozz 适配。
该规模超出 300 至 450 行的设计参考。
[逐帧净距](../../build/runs/20261213-212359-core-3c-support-rework-ce4263/paired-edge-contact.json)
包含两套角色的全部鞋底样本。

### 骨架归档

`AzureOzzBake source.glb --skeleton-only rig.ozz` 生成骨架归档。
[归档打包工具](../../tools/animation/pack_ozz_skeleton.py)将其写入派生 glTF。
原始动画通道保留原曲线、插值、事件和形变数据。
资源加载后，共享骨架绑定负责源节点与深度优先关节的映射。

`LocalToModelJob` 使用该绑定生成模型空间矩阵。
验证工具可逐关键时刻与四分点比较原件和派生资产。
信使与学徒的最大矩阵误差为 0.000000477、0.000000238。
它们均满足 0.00001 的矩阵门槛。
加载器按归档长度、节点名与父节点验证绑定，拒绝截断数据。

[双角色逐帧复验](../../build/runs/20261213-212359-core-3c-support-rework-ce4263/paired-native-contact.json)
使用带骨架归档的资产。信使最小鞋底净距为 +1.00 毫米。
学徒最小鞋底净距为 −0.48 毫米。两种坡台金标通过。
发行配置通过 18 项关联回归，批次为 6155。
[1080p 成片收据](../../build/runs/20261213-212359-core-3c-support-rework-ce4263/delivery-media.json)
记录信使 248 帧与学徒 490 帧的完整解码。
信使侧视段使用同一控制轨迹，覆盖悬空、触地与回稳。

### 原生轨道精度

信使、学徒和工装角色各验证八个线性骨骼片段。
独立工具以归档重读后的完整模型空间矩阵执行误差检查。
保留动态旋转键，优化平移、缩放及恒定旋转。
三套轨道归档均满足 0.00001 门槛。

单位旋转夹具的 `Animation` 矩阵误差为 0.00004317。
旋转量化的零点处于两个码值之间。
[上游压缩器](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/src/animation/offline/animation_builder.cc#L221)
在动画构建时写入半精度和量化旋转键。

轨道归档保存单精度键值。动态旋转的键密度按矩阵测量确定。
原生轨道使用归一化线性插值，旋转减键采用半角余弦差。
[上游轨道策略](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/include/ozz/animation/runtime/track.h#L124)
定义插值和优化距离。
[试验报告](../../build/runs/20261213-230626-ozz-native-track-precision-f30836/native-track-audit.md)
记录三套角色的误差、体积、正反夹具及取样范围。

[正式导出入口](../../tools/animation/README.md)以 `.ozztracks` 保存单精度原生轨道。
工具只写出通过归档重读和完整模型矩阵验收的片段。误差门槛为 `1e-5`。
信使、学徒和工装角色的 24 个片段通过导出和复核，最大误差为 `6.229e-6`。
兼容格式 `.ozz` 继续保存原生骨架和 `Animation`。播放器从 glTF 读取动画，含归档的骨架经过现役共享绑定求值。
[正式导出实测](../../build/runs/20261214-021138-core-3c-freeze-bd712d/tracks/results.json)

### 足底生产范围

使用 `32ecb87` 的七文件作为基线，按 Git 源码中去掉空白后含字符的行计数。表中覆盖基线和现役足底专用文件。

| 文件 | 基线 | 现役 |
| --- | ---: | ---: |
| `FootPlant.hpp` | 183 | 120 |
| `TwoBoneIK.hpp` | 45 | 0 |
| `FootSole.hpp` | 409 | 0 |
| `FootPlantConstraints.cpp` | 324 | 56 |
| `FootPlantSwing.cpp` | 176 | 29 |
| `RuntimeFootPlant.cpp` | 328 | 258 |
| `RuntimeFootPlant.hpp` | 132 | 61 |
| `OzzLegIK.hpp` | 0 | 133 |
| `FootPlantPelvis.hpp` | 0 | 19 |
| 合计 | 1,597 | 676 |

足底生产代码净减 921 行，约 57.7%。坡面、台阶和锁脚查询使用同一条 Jolt 接触路径。
腿链和踝部朝向分别由 ozz 的 `IKTwoBoneJob` 和 `IKAimJob` 求解。
鞋底网格测量在[金标工具](../../tools/foot_grounding/FootSole.hpp)中执行，统计范围包括七个现役生产文件。
[源码计数](../../build/runs/20261214-021138-core-3c-freeze-bd712d/source-cleanup.json)

### 足底姿态发布

骨盆、腿链和趾关节共用姿态发布入口。
锁脚复用本次腿链求值中的踝部矩阵。
三项关联单测及双角色 706 帧复查通过。
配对回放的控制状态和 3,591 条骨骼发布记录逐项一致。
候选补丁的 SHA-256 为 `b516def892730f24a2f2e1af18843e135596b87a75dc4755ff7a60868a0d6a78`。
足底处理由 [Jolt 接触查询](../../src/runtime/FootPlantSwing.cpp)和 [ozz 腿链求解](../../src/runtime/FootPlantConstraints.cpp)组成。
含原生骨架归档的资产通过共享骨架绑定调用 `LocalToModelJob` 求值。

### 鞋尖支撑覆盖

学徒两次转身右脚摆动时，第 238 至 240 帧和第 358 至 360 帧各出现三次低于平地 `slab` 的样本。
第 239 帧，鞋尖边缘顶点 3602、3603 低于地面 0.479 毫米，配置内最低探针仍高于地面 4.50 毫米，两处的水平距离约 60 毫米。
顶点权重以趾关节为主，占 99.67%。两段成片中右脚位置可辨，穿插无法从 1080p 全景单独辨认。
[顶点和探针量测](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/apprentice-missing-contact.json)

[学徒动作图](../../projects/Core3CShowcase/assets/apprentice.json)在左右鞋尖轮廓的对应位置各配置一个边缘点。
`toeSupportOffsets` 使用趾关节局部坐标，学徒配置的竖向接触余量为 3.5 毫米。
同程序完整回放中，信使 216 帧最低净距为 +0.998 毫米，学徒 490 帧最低净距为 +0.903 毫米，原六个负值样本落在 +4.476 至 +4.491 毫米。
角色位移、相机、动态刚体、动作状态、锁脚时序和落地恢复在配对回放中逐帧一致。
配对学徒记录的锁脚锚定高度差最大 2.227 毫米。每次连续锁定内的锚点保持固定。膝关节局部旋转差最大 2.336 度。信使足底记录逐帧一致。
[双角色净距及配对统计](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/paired-zero-contact.json)

学徒工程入口使用原始 glTF 模型执行同一条 490 帧路线，最低净距同为 +0.903 毫米。
[工程入口复验](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/apprentice-authoring-contact.json)

冻结快捷方式指向固定播放器、资源根和带骨架归档的工程。
两个入口的 706 帧回放逐项匹配成片验收的足底姿态、鞋底顶点与支撑净距。
证据文件分别记录录片与启动播放器的摘要。
[冻结入口回放](../../build/runs/20261214-021138-core-3c-freeze-bd712d/launch-replay.json)

冻结播放器通过坡道、平台金标及发行配置 18 项关联回归。
[冻结坡道金标](../../build/runs/20261214-021138-core-3c-freeze-bd712d/gold-ramp/results.json) ·
[冻结平台金标](../../build/runs/20261214-021138-core-3c-freeze-bd712d/gold-platform/results.json) ·
[回归日志](../../build/runs/20261214-021138-core-3c-freeze-bd712d/release-regression.log)

本机交付目录中的 `Core3CShowcase.lnk` 和 `Core3CApprentice.lnk` 启动两套冻结工程。
目录 `demos` 保存两部正式 04 成片及各自报告，`core3c-rollback-20261214` 保存回退副本。
[正式交付收据](../../build/runs/20261214-021138-core-3c-freeze-bd712d/release-receipt.json)

坡道及平台各以 430 帧对照回放验证，检测到 14 段及 13 段稳定支撑，最大漂移均低于 0.04 毫米。
发行配置 18 项关联回归全部通过。
[坡道金标](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/gold-ramp/results.json) ·
[平台金标](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/gold-platform/results.json) ·
[回归日志](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/release-regression.log)

信使与学徒的 1080p 成片分别完整解码 248 帧和 490 帧。信使成片末尾提供 32 帧侧视回放。
[成片收据](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/delivery-media.json) ·
[学徒两次转身的同机位画面](../../build/runs/20261213-234601-core-3c-zero-contact-4b1039/apprentice-turns-comparison.jpg)

### 关卡网格与动画绑定

[关卡会话](../../src/runtime/LevelSession.cpp)为启动关卡中的动画实体准备网格。
后台候选按关卡资源键准备网格。渲染器和[表现层](../../src/runtime/PresentationRuntime.cpp)按规范化路径借用同一网格。
角色实例只持有当前绑定，替换场景时随实例释放。动态加入的未预载资源和独立工具按需解析。
[启动测试](../../tests/ProjectStartupTests.cpp)以缺失源文件的夹具验证复用、换代与旧快照存活。

## 评估基线

[物理世界](../../src/runtime/PhysicsWorld.cpp)已调用 Jolt 5.6.0 的 `ExtendedUpdate`。
第 389 至 395 行设置胶囊体和坡度。第 448 至 452 行设置上阶和起跳离地。
仍有两条速度计算路径，跳跃缓冲、重力和地面速度各有处理。
建议由 [CharacterMotor](../../src/runtime/physics/CharacterMotor.hpp) 统一产生目标速度和跳跃意图。
台阶、贴地、陡坡和推撞交给 [Jolt](https://github.com/jrouwe/JoltPhysics/blob/v5.6.0/Jolt/Physics/Character/CharacterVirtual.h)。
角色配置声明步高、坡度、下探距离和最大推力。重力与支撑速度各合成一次。

[第三人称相机](../../src/runtime/ThirdPersonCamera.hpp)第 62 至 90 行按运动趋势预测六步。
触发依据是轨道变化和目标位移，源码中未见按中庭名称分派。
建议保留球扫、遮挡回缩和恢复阻尼。初始俯角与预测时长放入相机配置。
窄廊、急转、变帧率和贴墙轨迹通过后，才可删减预测分支。

[表现层](../../src/runtime/PresentationRuntime.cpp)第 14 至 34 行按路径、大小和时间戳缓存网格。
八项后整表清空，未命中会调用 `loadGltfAsset`。
[关卡会话](../../src/runtime/LevelSession.cpp)也准备网格。重复读取的次数和耗时待测。
建议关卡候选持有只读网格及动画数据，表现层按资源指纹借用。
工具和热重载共用同一解析入口。候选失败保留现有快照，过期引用随最后一帧释放。

## 骨骼求值与兼容

[状态机](../../src/runtime/AnimationStateMachine.cpp)承载版本 1 至 6 的解析、时间轴、分支和分层。
[图求值](../../src/animation/AnimationGraph.cpp)负责版本 6 的参数与状态选择。
[姿态入口](../../src/animation/PresentedPose.hpp)还会选择多源、双片段与惯性姿态。
[表情](../../src/animation/ExpressionPose.cpp)包含形变权重与骨骼修正，两者需要分别迁移。

建议在导入时把旧状态、步态相位、事件、信号和遮罩转换成统一图。
导入器保留版本诊断、原件和可审阅差异。无法等价转换时拒绝发布并指出字段。
运行时只执行统一图。每次过渡只提交一份采样计划，打断时保留当前姿态和速度。
惯性衰减是过渡策略，须验证打断连续性后才能合并旧实现。

| 环节 | 唯一求值入口与职责 |
| --- | --- |
| 采样 | `SamplingJob` 读取离线片段。骨架与片段共享，每个并发采样流独占上下文。切换资源时失效。 |
| 分层 | `BlendingJob` 接收关节权重与加法层。图层持有时间和事件。表情形变、道具事件和根运动各保留独立语义。 |
| 空间变换 | `LocalToModelJob` 生成模型空间变换。适配器用关节映射与逆绑定矩阵生成蒙皮数据。 |
| 接触与注视 | 骨盆下沉后用 `IKTwoBoneJob` 解腿，`IKAimJob` 修正注视。将修正写回局部姿态，再更新受影响的子树。 |

足底只接收接触相位、脚踝偏移、支撑点、法线和平台速度。
物理层提供批量查询。无命中时逐步释放约束，瞬移时清空历史。
鞋底顶点和三角形扫掠保留为离线穿插检测。换模用骨架映射与足部标记验证。
通用足底以 300 至 450 个生产非空行为设计参考。
验收依据为职责收敛、同一求解链和完整场景回归。

## 预计删并范围

行数按 UTF-8 源码中非空行统计，含注释和声明。预计值为审查范围。
迁入导入器、适配器与测试的行数须单列，净减少量以最终差异为准。

| 源码范围 | 当前行数 | 预计处理 |
| --- | ---: | --- |
| [FootPlant](../../src/animation/FootPlant.hpp)、`FootSole.hpp`、`TwoBoneIK.hpp` | 183、409、45 | 移出鞋底几何诊断，替换手写双骨解算。 |
| [RuntimeFootPlant](../../src/runtime/RuntimeFootPlant.cpp) 及[声明](../../src/runtime/RuntimeFootPlant.hpp)、[约束](../../src/runtime/FootPlantConstraints.cpp)、[摆动](../../src/runtime/FootPlantSwing.cpp) | 328、132、324、176 | 七文件基线共 1,597 行。运行时保留统一的接触查询、锁定、释放和求解。 |
| [AnimationStateMachine](../../src/runtime/AnimationStateMachine.cpp) 及[声明](../../src/runtime/AnimationStateMachine.hpp)、[LocomotionBlend](../../src/animation/LocomotionBlend.hpp) | 437、84、114 | 合并 635 行的职责，旧格式归导入器，运行逻辑归统一图。 |
| [AnimationBlend](../../src/animation/AnimationBlend.cpp)、[PoseInertializer](../../src/animation/PoseInertializer.hpp) | 58、112 | 替换混合运算，保留经验证的速度衰减语义。 |
| 图实现、表情实现、表现层实现 | 286、372、245 | 保留图与表情数据。表现层预计移除约 25 行缓存与重复解析。 |

[glTF 加载器](../../src/assets/GltfLoader.cpp)内的片段采样和姿态混合也在替换范围内。
应同时审查编辑器预览、离屏捕获和播放器，避免各自再采样一次。

## 构建、体积与许可

评估基准为 [ozz-animation 0.17.0](https://github.com/guillaumeblanc/ozz-animation/releases/tag/0.17.0)，提交 `744eb9d`。
[项目清单](../../vcpkg.json)锁定的 vcpkg 基线 `2bc124da` 未收录该端口。
建议沿用项目的覆盖端口机制，锁定完整提交、源码摘要和补丁来源。
[上游构建](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/CMakeLists.txt)要求 CMake 3.30。
[引擎](../../CMakeLists.txt)声明最低 3.20，依赖构建环境需单独核验。

播放器私有链接 [ozz_animation 与 ozz_base](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/src/animation/runtime/CMakeLists.txt)。
[离线转换库](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/src/animation/offline/CMakeLists.txt)仅供资产构建使用。
关闭示例、测试数据和无关转换器。统一运行库、编译选项与指令集。
[MIT 许可](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/LICENSE.md)要求保留版权及许可声明，随发行包归档。

新增成本包括运行库代码、压缩片段、采样上下文和姿态缓冲。
离线缓存键包含源内容、骨架映射、采样设置和转换器版本。
安装包按同一配置比较程序、动态库和片段总字节数，另测峰值内存与构建时间。
本次为只读评估，体积增量和采样收益均待实测。

## 迁移与回归

批准后先冻结四项基线，再用独立工具对照两种求值结果。
覆盖阶跃、线性和三次插值，核对坐标系、非均匀缩放、根运动与形变。
压缩误差按现行姿态容差验收。越界时保留原件并终止迁移。
通过后切换单一运行入口，删除旧分派。回滚使用整套基线程序与资源清单。

| 标杆 | 迁移边界与通过条件 |
| --- | --- |
| 通用第三人称 | 信使、学徒和工装角色只换数据。复验坡面、台阶、推箱、跳跃、打断、贴墙及足底穿插，保留 30、60、120 Hz 回放。 |
| 室内 | 逐帧核对拿杯 441 帧、遮挡与放回。开关窗各 563 帧，重启回读八项存档。核对表情与道具事件。 |
| 中庭 | 对齐 780 帧的角色、镜头与重载轨迹，核对 109 个刚体和 15 条弹簧骨链。GPU 与 CPU P95 上限分别为 13.81 和 8 毫秒。 |
| 海天 | 保持独立渲染路径。两景 1080p 各测 480 帧，GPU P95 至多 8 毫秒。复验偏轴、反射、水线与白沫。 |

先跑 `PhysicsInput`、`ThirdPerson`、`AnimationGraph`、`PosePostProcess` 与 `ExpressionPose`。
再验证编辑器、播放器和独立工具的构建、热重载、撤销与保存重开。
所有既有回归和授权条件保持有效。

总控负责依赖接入与四项验收汇总。
各标杆按本表提供实机证据。
