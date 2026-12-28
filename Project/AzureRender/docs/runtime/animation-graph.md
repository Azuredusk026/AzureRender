# 动画图与姿态采样

[状态机](../../src/runtime/AnimationStateMachine.hpp)管理实体的播放状态、事件和独立层时钟。
[动画图](../../src/animation/AnimationGraph.hpp)读取参数，计算同步相位和带权采样。
每个播放实例拥有自己的输入、时钟与过渡历史。
工具可直接驱动状态机，运行时由呈现服务写入输入。

## 版本与输入

`schemaVersion` 为整数，范围为 1 至 7。
[导入器](../../src/animation/AnimationGraph.cpp)将各版状态和条件编入同一张图。
第 1 至 5 版的隐式参数编译为初值为假的布尔参数，过渡按[动画契约](third-person-animation.md)排队。
第 2 至 5 版可使用步态配置。播放器通过 `advance` 的第三个参数传入速度。
图按移动距离和混合步幅推进相位。撤销速度输入时清空步态历史。
第 6 和 7 版使用下列参数和条件，支持随时切换目标。
第 7 版的[多层动画图](../architecture/animation-layers.md)共享根参数表。
每张图最多声明 128 个参数、4096 个状态和 4096 条条件边。

| 类型 | 默认值 | 比较运算 |
| --- | --- | --- |
| `float` | 必填，有限单精度数 | `==`、`!=`、`>`、`>=`、`<`、`<=` |
| `int` | 必填，32 位有符号整数 | 同浮点数 |
| `bool` | 必填，布尔值 | `==`、`!=` |
| `trigger` | 默认为 `false` | 等于 `true` |

每个参数名唯一，长度为 1 至 64 字节。
每条边包含 1 至 32 个条件，默认运算为相等。
每次 `advance` 在起始状态按声明顺序选中第一条满足条件的边。
`match` 默认为 `all`，所有条件都满足时消耗其中的触发器。

`any` 只采用第一个满足的条件。
该条件为触发器时消耗一次。
其余触发器保留到命中或由参数补丁清零。
条件边将目标状态写回动画播放器。
`timeline` 和 `branches` 按帧内时间边界执行。
若同帧继续切换，最后一条定时边决定写回规则。

## 实时输入

剧情或脚本可在一次回调内[提交整组输入](scripts-gameplay.md)。
整组参数在下一次图求值时供根图和各子图读取。
状态条件选择动作和表情，`timeParameter` 选择片段的采样位置。
图层的 `weightParameter` 指定一个已声明的浮点参数。

例如，视线片段采用 `LookScale` 选取目标方向。
口型层采用 `MouthWeight` 控制发音幅度。
眨眼与发音轨道共享面部网格时，分别声明 `morphChannels`。
参数名称由图资产给出。

## 步态配置

下例按速度混合，并按触发器切换到二维移动。
`clip` 指向模型中的片段索引，索引从零开始。
状态的 `clip` 提供事件轨和状态元数据。
各版的 `samples()` 均返回当前片段、时间、权重与循环标记。
[姿态入口](../../src/animation/PresentedPose.hpp)通过 `sampleAnimationBlend` 求值，
再按声明顺序应用遮罩层。启用[惯性过渡](animation-inertialization.md)时仅采样目标。

```json
{
  "schemaVersion": 6,
  "initial": "walk",
  "parameters": [
    {"name": "speed", "type": "float", "default": 1},
    {"name": "strafe", "type": "float", "default": 0},
    {"name": "grounded", "type": "bool", "default": true},
    {"name": "mode", "type": "int", "default": 0},
    {"name": "turn", "type": "trigger"}
  ],
  "states": [
    {
      "name": "walk", "clip": 0, "syncGroup": "feet",
      "blendSpace": {
        "x": "speed",
        "samples": [
          {"x": 0, "clip": 0, "duration": 1},
          {"x": 2, "clip": 1, "duration": 0.5, "phaseOffset": 0.25}
        ]
      }
    },
    {
      "name": "steer", "clip": 2, "syncGroup": "feet",
      "blendSpace": {
        "x": "speed", "y": "strafe",
        "samples": [
          {"x": 0, "y": 0, "clip": 2, "duration": 1},
          {"x": 2, "y": -1, "clip": 3, "duration": 0.8},
          {"x": 2, "y": 1, "clip": 4, "duration": 0.8}
        ]
      }
    }
  ],
  "transitions": [
    {
      "from": "walk", "to": "steer", "blendSeconds": 0.2,
      "conditions": [
        {"parameter": "grounded", "value": true},
        {"parameter": "mode", "op": ">=", "value": 1},
        {"parameter": "turn"}
      ]
    },
    {
      "from": "steer", "to": "walk", "blendSeconds": 0.15, "match": "any",
      "conditions": [
        {"parameter": "grounded", "value": false},
        {"parameter": "mode", "value": 0}
      ]
    }
  ]
}
```

## 基础状态即时播放

六版和七版参数图通过[脚本接口](scripts-gameplay.md)调用 `play_animation_state`。
本次调用只定位目标节点的基础状态。即使目标与当前状态相同，仍清除上一段的淡入并从零开始。
事件在下一次演出更新时按新片段的起点和步长采集。一次调用只重播一次，持续播放期间无需逐帧调用。

参数由基础图整批校验，子图在演出更新时取得输入快照。
表情状态、口型权重、视线采样、装备选择和其他时钟遵循各层现有配置。
联动节点保留各自的播放进度。

[混合空间](../../src/animation/BlendSpace.cpp)的各轴绑定不同的浮点参数。
一维空间需要 2 至 32 个不同坐标。
相邻样本线性插值，区间外取最近端点。
二维空间需要 3 至 32 个互异点，且至少三点构成三角形。

加载时按横纵坐标排序，并沿凸包扩展三角网。
网内按重心坐标计算权重，网外取凸包最近点。
`duration` 须匹配模型片段时长，范围为 0.01 至 600 秒。
`phaseOffset` 取值为零至一，包含零，排除一。

每个混合空间使用独立的循环相位。
同名 `syncGroup` 共享相位，单片段加入同步组时须声明时长。
相位按目标样本的加权频率推进，每帧每组推进一次。
样本时间为相位加偏移后的小数部分乘片段时长。

淡化时长为 0 至 10 秒，使用墙钟时间。
打断时保留当前混合结果，各来源继续播放。
同一同步组中的相同采样合并权重。
超过 32 个采样时，保留所有目标采样。
裁去权重最小的来源，按比例将权重分给剩余来源。

## 层级遮罩

下例用于机械臂，挂钩随支架运动并叠加自身偏移。
`includeDescendants` 默认为 `false`。
开启时，每条根路径包含其全部后代，重叠路径仅采样一次。
层的声明顺序决定覆盖和叠加的次序。

```json
{
  "schemaVersion": 6,
  "initial": "hold",
  "parameters": [],
  "states": [{"name": "hold", "clip": 0}],
  "transitions": [],
  "clipLayers": [
    {
      "id": "swing", "clip": 1, "bones": ["rig/mount"],
      "includeDescendants": true, "blendMode": "override",
      "rate": 2, "weight": 0.5
    },
    {
      "id": "hook", "clip": 2, "bones": ["rig/mount/hook"],
      "blendMode": "additive", "referenceSeconds": 0.125,
      "weight": 0.25, "loop": false
    }
  ]
}
```

每张图可配置一至八层，每层有独立的权重、速率和播放时间。
覆盖层向目标局部姿态插值。
叠加层以同片段参考帧计算增量。
绑定时校验路径、片段索引和参考帧时间。

遮罩层也可驱动 `AZURE_node_opacity` 节点轨道。
覆盖层从当前局部不透明度向采样值插值。
叠加层把采样值与参考值之差乘以权重，再加到当前值。
结果限制在零到一，逐层计算后沿父子路径相乘。

未绑定不透明度轨道的节点保留当前不透明度。
仅绑定不透明度的节点沿用已有局部变换。
例如机械臂挂钩切换工具时，工具可跟随手臂运动。
角色头饰也可在同一骨架上通过阶梯曲线切换。

## 同层显隐选择

版本 7 的覆盖层可用 `visibilitySets` 把互相独立的装饰选项附到现有姿态。
每组有一个根图参数和一张节点表。选项从零开始，空列表表示整组隐藏。
以下为覆盖层片段。模型上第 12、13、14 号节点组成一组，第 21 号节点组成另一组。

```json
{
  "blendMode": "override",
  "visibilitySets": [
    {"parameter": "Frames", "choices": [[], [12, 13], [12, 14]]},
    {"parameter": "Badge", "encoding": "normalized", "choices": [[], [21]]}
  ]
}
```

`encoding` 默认是 `index`，读取根图的 `int` 参数。
`normalized` 读取闭区间 [0, 1] 内的 `float` 参数，区间等分为选项数份，1 选中最后一项。
控制器可用 `(i + 0.5) / n` 指向第 `i` 个区间的中心。上例中可同时更新两组。

```lua
self:set_animation_parameters({{"Frames", 2}, {"Badge", 0.75}})
```

此时节点 12、14 和 21 显示，13 隐藏。有效层权重和节点权重决定混合强度。
输入类型或范围错误时整批拒绝，关联动画器使用各自的选项表逐项检查。
运行报告在 `layers[].selections` 中按参数名记录解码后的下标。

Unity 发布配置可在 `uiPresentation.inventory` 内设置 `visibilitySets` 为 `true`。
每个有装备的动画器预留一个覆盖层，各槽位独立使用归一化参数。
控制器继续读写已发布的槽位键和选项序号。关闭时使用已有的阶梯曲线。
启用该选项的项目需使用支持 `visibilitySets` 的 Player。

若静态隐藏的空父节点下所有网格均由装备选项接管，发布器将显隐权交给这些网格。初始选择和关闭状态仍由各自的选项决定。含未接管网格、既有显隐选择、独立透明度动画或半透明权重的父节点保留原遮挡。此规则同时适用于阶跃采样和原生显隐集合。

## 调用与检查

以下示例使用步态配置，`model` 为已加载的模型。
每次更换骨架时按新路径重新绑定。
`setParameters` 在整批输入校验通过后写入。
类型错误、未声明的参数和无效的骨骼路径会引发异常。

```cpp
auto machine = azurerender::AnimationStateMachine::parse(document);
machine.bindSkeleton(azurerender::animationSkeletonPaths(model));
azurerender::validateMaskedAnimationLayers(model, machine.clipLayers());
machine.set("mode", 1);
machine.set("speed", 1.5F);
machine.trigger("turn");
machine.advance(1.0 / 60.0);
azurerender::NodeAnimationFrame frame;
frame.samples = machine.samples();
frame.clipLayers = machine.presentationClipLayers(nullptr);
auto pose = azurerender::samplePresentedAnimationPose(model, frame);
```

运行时通过 `PresentationRuntime::setAnimationParameters` 写入命名参数。
存在[运动黑板](../../src/gameplay/MovementBlackboard.hpp)时，[运动绑定](../../src/runtime/MovementAnimationBinding.hpp)在推进前刷新名称和类型都匹配的输入。未声明的参数和同名异型参数由图或脚本管理。

| 类型 | 输入与单位 |
| --- | --- |
| 浮点数 | 水平速率 `speed`、前进速度 `forwardSpeed`、横移速度 `strafe` 和垂直速度 `verticalSpeed` 均以米每秒计。水平加速度大小 `acceleration` 以米每二次方秒计。 |
| 浮点数 | `direction` 表示相对角色朝向的角度，单位为度。`slopeCosine` 为地面法线的竖直分量。 |
| 布尔值 | `grounded` 表示角色是否接地。 |
| 整数 | `phase` 按接地、起跳、腾空、落地、滑坡的顺序取 0 至 4。 |

编辑器预览从图中读取默认值。
[自动测试](../../tests/AnimationGraphTests.cpp)覆盖步态与机械臂两种用法。

## 编辑器预览

编辑时校验每个状态及其全部样本的片段索引和时长。
校验失败保留原组件配置。
预览与时间线都按模型骨架展开层级遮罩。
表达字段中的 `clipLayerTimes` 最多容纳八个键，控制有时间参数的层。

[编辑器工作流测试](../../tests/EditorWorkflowTests.cpp)检查撤销、重做和保存重开。
测试按同一时刻的骨骼世界矩阵核对两种预览与运行时姿态。

```powershell
ctest --test-dir build/ninja-msvc-release -R "AzureEngine\.(AnimationGraph|GameplayPresentation|PresentationRuntime|EditorWorkflow)$" --output-on-failure
```
