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
