# 动画逐帧预览与表情导出

在项目或独立场景的层级树选择模型，打开 `Animation Preview` 面板。
渲染工作台的停靠标签简写为 `Animation`。
面板使用[动画图](animation-graph.md)的状态、片段和骨骼绑定。
模型缺少动画组件时，面板直接列出模型片段。
静态模型也可以单独预览形态键。

宽底栏将片段、逐帧和播放控制并排显示。
滚动下方区域可查看形态键、表情和关卡动画组件。
窄侧栏按列向下排列，播放设置位于表情预览之后。

## 逐帧预览

在 `Frame Step` 选择 24、30 或 60 FPS，默认值为 30。
当前帧从零计数，终点取片段时长内的最后一个整帧。
前进和后退先将当前时间对齐到最近的帧，再移动一帧。
结果限制在片段首尾之间，步进后暂停。

`Reset` 返回当前状态的第零帧。
`Play` 和 `Pause` 控制选中节点的时间轴。
`Clear` 释放该节点的预览轨道，恢复场景提供的姿态。
首次步进使用宿主提供的当前片段和采样时间。

每个文档最多同时预览 32 个节点。
时间轴支持 0 至 600 秒，播放速率支持 0.05 至 4 倍。
切换选择保留其他轨道。
文档内容或资产版本变化后，服务释放失效绑定。

## 形态键与表情

`Morph Targets` 按模型节点和目标序号列出滑块。
同一节点的多个图元共享同一组权重。
独立模型节点保留各自的权重。
面板支持搜索名称。未命名的目标显示为 `Target #i`。
表情文件保留加载器生成的 `target-i` 绑定标识。

单个模型的预览最多支持 64 个独立目标。
滑块接受 0 至 1 的有限数值，越界输入拒绝生效。
首次修改以当前权重为起点，步进和跳转保持覆盖。
`Reset All Morphs` 将全部目标权重设为零。

在 `Expression Pose` 填写名称，点击 `Save Expression Pose`。
文件位于项目的 `config/expression-<name>.json`。
名称可用一至四十个英文字母、数字、连字符和下划线。
同名文件受到保护。

输入已有预设名，点击 `Preview Expression` 在当前动作上预览。
预览要求文件名与内部标识一致，骨骼指纹与模型匹配。
场景提供的待机动作继续播放。已有时间轴沿用其片段和时间。
点击 `Stop Preview` 恢复原表情，显式设置的滑块权重仍然生效。

预览只读取文件。撤销和重做使用操作时已校验的预设内容。
资源重新绑定后预览失效。不同文档各自保存当前选择。

导出使用第一版 `ExpressionPose`，记录骨骼指纹、节点路径、目标标识和权重。
保存前先解析并绑定到当前骨骼。
文件大小上限为 256 KiB。
撤销和重做先核对磁盘内容，保留外部修改。

## 操作契约

面板和自动工具使用同一组编辑操作。
预览历史按文档保存，连续拖动合并为一次操作。
预览和导出保持关卡内容及脏标记不变。
`Level Animator` 分区明确修改关卡中的动画组件。

| 操作 | 参数 | 效果 |
| --- | --- | --- |
| `animation.describe` | 无 | 查询全部活动轨道的时间、帧号、速率和覆盖值 |
| `animation.fps` | `node`、`fps` | 选择步进帧率 |
| `animation.step` | `node`、`frames` | 按 `-1` 或 `1` 单帧步进 |
| `animation.reset` | `node` | 回到当前片段起点并暂停 |
| `animation.seek` | `node`、`time`，可选 `state`、`previous`、`crossfade` | 定位并求值 |
| `animation.sample` | 同 `animation.seek` | 只读求值关卡配置，保持轨道和历史不变 |
| `animation.configure` | `node`、`speed`、`loop` | 修改播放速度和循环状态 |
| `animation.play`、`animation.pause` | `node` | 播放或暂停轨道 |
| `animation.clear` | 可选 `node` | 释放指定轨道，省略时释放全部 |
| `animation.morph.describe` | `node` | 查询目标序号、模型节点、名称和权重 |
| `animation.morph.search` | `query` | 设置面板过滤词 |
| `animation.morph.preview` | `node`、`index`、`weight` | 修改一个从零计数的目标 |
| `animation.morph.reset` | `node` | 清零所有权重 |
| `animation.expression.name` | `name` | 设置导出名称 |
| `animation.expression.preview` | `node`，可选 `name` | 预览已保存的表情，省略名称时解除预览 |
| `animation.expression.save` | `node`、`name` | 创建表情文件并返回路径和预设 |

[预览服务](../../src/editor/animation/AnimationPreviewService.cpp)在编辑线程持有轨道。
绑定缓存只保留姿态求值数据，几何和纹理由渲染器持有。
单一模型节点通过 `NodeAnimationFrame::morphOverrides` 提交权重。
多个独立节点通过只读采样姿态提交各自的权重。

[操作注册](../../src/editor/animation/AnimationOperations.cpp)统一校验请求并提供历史检查点。
[原生回归](../../tests/AnimationPreviewServiceTests.cpp)覆盖帧边界、权重预算、导出重开和文件冲突。
