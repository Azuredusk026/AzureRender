# 角色动画与第三人称控制

## 数据流与职责

角色移动以固定步推进。表现层读取最近一次完成的物理结果。
动画图以状态、参数和时间为输入，输出带权样本及分层指令。
骨骼约束读取采样姿态。蒙皮与渲染消费最终姿态。
音频由运行宿主消费事件。图求值可在无场景和声卡的进程中测试。

| 阶段 | 数据所有者 | 验收重点 |
| --- | --- | --- |
| 移动意图与物理 | 角色实例持有计时器、跳跃输入和支撑面历史。 | 接地、起跳、腾空、落地和滑坡的边界。 |
| 运动快照 | [MovementBlackboard](../../src/gameplay/MovementBlackboard.hpp) 持有支撑面相对速度、加速度、相对朝向、地面法线及阶段。 | 平台静止站立时相对速度归零。角色转向跨越角度边界时取最短弧。 |
| 动画图 | 每个实例持有参数、状态、同步组时钟和源权重。 | 触发器只消费一次。连续打断保持当前姿态贡献。 |
| 骨骼约束 | 每个角色持有接触锚点、视线目标及弹簧历史。 | 骨盆先于腿部解算。瞬移清除历史，暂停期间时钟保持不变。 |
| 相机与呈现 | 每台镜头独立维护跟随点、遮挡距离、肩偏和视场。 | 近障立即收臂，离障阻尼恢复。角色淡出局限于当前视角。 |

## 动画求值

[动画图文档](../runtime/animation-graph.md)第六版支持浮点数、整数、布尔值与触发器。
同一转移内可要求全部条件成立或任一条件成立。
[运动参数绑定](../../src/runtime/MovementAnimationBinding.hpp)只写图中声明的运动量。
移动系统拥有物理阶段。图负责决定动画状态和步态权重。
脚本通过显式参数和单次信号表达交互意图。
第一至第五版文档保留原有时间线、事件与混合行为。

单轴混合用于按速度选步态，双轴混合用于前进和横移。
同组片段按归一化周期采样。相位偏移由足部接触标定。
骨骼遮罩按层级路径展开，覆盖和加法层分别定义权重与参考姿态。
上身、面部和基础移动层各自维护采样时间。

打断采用多源交叉淡化。切换点保留当前实际样本和权重。
该方法可沿用现有蒙皮采样器，代价是过渡期间需要采样多个源。
惯性化适合限制源采样数量，但需要引入姿态和速度历史。
选择依据为中途反向、起停、跳落和连续动作打断的回放结果。
参考 [UE 混合节点](https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-blend-nodes-in-unreal-engine)、
[Unity 动画层](https://docs.unity3d.com/cn/2018.3/Manual/AnimationLayers.html)
和 [ozz 运行时](https://guillaumeblanc.github.io/ozz-animation/documentation/animation_runtime/)。

## 约束与人形重映射

[约束栈](../runtime/pose-post-process.md)按依赖顺序求值。骨盆根据支撑脚的可达距离平滑下沉，设最大位移。
双骨腿部约束在可达区间内求解，按接触置信度和坡面法线调节脚掌。
视线节点接收模型空间目标或场景节点。次级骨链最后处理躯干碰撞。
接触、视线、骨链分别提供运行观测，允许独立关闭。

人形映射以语义关节、唯一骨骼路径和静止姿态为基础。
角色导入时验证左右链、上游关节、长度、局部轴与单位。
源姿态相对绑定姿态的旋转增量转换到目标骨骼局部坐标。
角色位移由控制器持有。根骨轨迹的保留策略在资产导入时确定。
每套骨架独立标定脚底偏移、胶囊、膝盖弯曲方向和次级链。

## 第三人称控制

[移动与相机设计](../runtime/modern-movement-camera.md)定义加速、急停、折返、空控和跳跃窗口。
跳跃预输入和离地宽限分别计时，单次输入只产生一次起跳。
刚体推撞使用质量、相对速度和有界冲量，记录箱体位移与支撑状态。
跟随点先阻尼，再对期望镜位执行球扫。碰撞安全优先于期望镜距。
参考 [Mover](https://dev.epicgames.com/documentation/unreal-engine/mover-features-and-concepts-in-unreal-engine)
和 [Jolt CharacterVirtual](https://jrouwe.github.io/JoltPhysicsDocs/5.2.0/class_character_virtual.html)。

## 示例角色

[UE5 第三人称模板](https://dev.epicgames.com/documentation/zh-cn/unreal-engine/third-person-template-in-unreal-engine)中的 Manny 贯穿编辑器、探索关、Sky Steps、庭院和游乐场。导入器以 `SKM_Manny_Simple` 为预览骨架，检查 89 个蒙皮关节、两组材质和八个动作片段。蓝色向导保留相同的关节路径，只采样待机动作。

[本机导入](../../projects/Core3CShowcase/README.md#本机资源) · [人形映射](../runtime/humanoid-assets.md) · [回放记录](core-3c-anim-purification.md)

游乐场用一米主格与十分之一米细分标示距离。
远处格线以多级渐远纹理过滤。验证台阶、斜坡、门框、立柱、高低台和动态箱。
验收保留输入、加载时间、帧耗分位数、切场资源计数和实际成片。
