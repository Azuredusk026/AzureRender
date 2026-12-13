# 动画姿态惯性化

第 6 版动画图在根对象中声明 `"inertialization": {"schemaVersion": 1}`。
过渡时长沿用各条边的 `blendSeconds`，单位为秒。
零时长立即切换，省略配置的动画图使用常规交叉淡入淡出。

## 采样接口

每个角色各持有一个 `azurerender::PoseInertializer`，生命周期与骨架绑定一致。
独立工具可在状态机推进后调用以下接口。示例中 `delta` 为本次经过的秒数。

```cpp
#include "animation/PoseInertializer.hpp"
#include "animation/PresentedPose.hpp"
#include "runtime/AnimationStateMachine.hpp"

// Keep this object alongside the state machine.
azurerender::PoseInertializer history;

// Run once per frame after applying parameters and triggers.
machine.advance(delta);
azurerender::NodeAnimationFrame frame;
frame.samples = machine.samples();
frame.clipLayers = machine.presentationClipLayers(nullptr);
auto pose = azurerender::samplePresentedAnimationPose(asset, frame);
history.apply(asset, pose, machine.inertialization(), delta);
```

惯性化期间，`machine.samples()` 仅提供目标状态的片段。
目标使用混合空间时，样本数等于当前有效的目标样本数。
每次切换会更新请求序号，重复读取同一请求只推进时间。
骨架更换或时间轴跳转时调用 `history.reset()`。

## 运行时接入

每个启用惯性化的动画实体持有独立的姿态历史。
`PresentationRuntime::updateCharacterPose` 向姿态栈传入当前过渡请求。
姿态栈先采样目标片段和遮罩层，再计算局部惯性姿态。
`NodeAnimationFrame::inertialPose` 保存只读采样结果。
表情、脚锁、注视和弹簧骨按顺序叠加，渲染复用同一份基础姿态。
新一轮求值先清除帧缓存，更换网格时清除历史。

使用 [动作连续性工具](../../tools/animation_continuity/README.md) 观察打断时刻。
每秒 60 帧的回座测试在第 570 帧记录到右大腿角速度差 0.95 度每秒。
同一回放全段速度峰值为 263.40 度每秒。
角速度变化量衡量切换连续性，全段峰值用于检查动作幅度和时间分配。

## 姿态与时间

每个骨节保存最近两帧的局部姿态和采样间隔。
触发器打断过渡时，以上次输出的姿态和估算速度作为下一段起点。
[姿态历史](../../src/animation/PoseInertializer.cpp)使用
[ozz 的四元数运算](https://github.com/guillaumeblanc/ozz-animation/blob/0.17.0/include/ozz/base/maths/quaternion.h)
求相对旋转并复合角速度修正。
平移和缩放使用分量差分。旋转先取相对四元数，再用旋转向量计算角速度。
同一旋转可以写成符号相反的四元数，旋转向量按上一帧的弧长选择连续分支。

设归一化时间为 `u`、过渡时长为 `T`。
目标姿态的权重为 `u³(10 − 15u + 6u²)`。
起始速度的权重为 `T u (1 − u)³ (1 + 3u)`。
两项相加给出平移和缩放的修正结果，角速度项通过旋转复合施加。
过渡结束时速度修正归零，角色完全跟随当前目标。
姿态惯性化针对局部平移、旋转与缩放。表情权重和事件沿用各自的时钟。

## 连续性回归

`tests/AnimationGraphTests.cpp` 在每秒 30、60、120 帧下连续打断 30 次。
每次间隔 0.1 秒，过渡时长为 0.5 秒。
测试核对角速度变化量随步长缩短而收敛，并逐帧检查单目标采样数。
另测零时间步、立即切换、历史清空、四元数符号交替和非法输入。
实际动作的峰值还取决于目标曲线与过渡时长，需分开记录打断瞬间和全段峰值。

### 随机打断回放

随机回放使用 MT19937，种子为 `0x3C2026`。
输入包含 120 次切换，其中 119 次打断正在进行的过渡。
请求间隔为 67 至 233 毫秒，过渡时长为 300 至 500 毫秒。
三种采样率共享请求时刻，沿相同轨迹更新混合参数。

回放覆盖一个一维混合空间和两个二维混合空间，共八个片段。
参数轨迹经过内部和边界，逐帧检查一至三个有效目标片段。
采样次数按采样器处理的正权重片段累计。
角速度由相邻帧的相对四元数计算，单位为弧度每秒。

| 采样率 | 帧数 | 交叉淡入淡出采样总数 | 惯性化采样总数 | 打断处最大角速度变化量，交叉淡入淡出 / 惯性化 | 全程角速度峰值，交叉淡入淡出 / 惯性化 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 30 Hz | 564 | 4,338 | 1,424 | 3.421 / 0.337 | 2.596 / 4.889 |
| 60 Hz | 1,127 | 8,679 | 2,846 | 3.507 / 0.094 | 2.600 / 4.921 |
| 120 Hz | 2,253 | 17,362 | 5,689 | 3.549 / 0.025 | 2.608 / 4.912 |

交叉淡入淡出每帧最多采样八个片段，惯性化每帧最多采样三个。
断言核对打断处的角速度变化量收敛，以及全程角速度峰值的稳定性。
总数反映该回放的片段采样工作量。整帧耗时需通过实机回放测量。

在 AzureRender 目录构建 `AzureAnimationGraphTests`，执行下列命令查看逐帧采样次数的分布。
将构建目录换为 `build/ninja-msvc-debug` 可复验 Debug 配置。

```powershell
ctest --test-dir build/ninja-msvc-release -R '^AzureEngine[.]AnimationGraph$' -V
```
