# 骨骼姿态后处理

## 求值顺序

`PresentationRuntime` 为每个动画器持有一套后处理状态。
`AzureRuntime` 在主线程读取物理结果和场景变换。
姿态以片段混合、骨骼遮罩和表情求值结果为输入。
骨盆下沉、双腿约束、朝向和弹簧链依次求值。

后处理结果写入同一层 `RuntimeBoneLayer`。
局部旋转和可选平移覆盖对应骨骼。
渲染端保留原表情及权重，按骨骼索引和名称核验绑定。
后处理仅影响显示骨架，物理胶囊由角色控制器驱动。

## 同帧基础姿态复用

动作图根节点可设置 `reuseSampledPose`，类型为布尔值。
默认关闭。开启时，活动的后处理栈保留当前帧基础姿态。
基础姿态包含片段混合、骨骼遮罩及已启用的惯性过渡。
表情、双腿约束和弹簧链仍按原顺序计算。

渲染器从这一基础姿态应用最终的表情与运行时骨骼层。
采样结果的有效期只覆盖当前帧。
导入、片段索引和动画时钟保持原有语义。

模型和采样数据由展示层缓存，各动画器共享只读引用。
模型重新绑定时重建骨骼索引并清空历史状态。
动画器停用或场景替换时释放对应状态。
绑定失败会记录展示错误，并停用该实例的后处理。

## 足部与骨盆

动画图通过第 1 版 `footPlant` 配置双腿和接触相位。
输入可用步态采样或第 6 版动画图的片段权重。
完整鞋底、台阶和支撑约束见[第三人称足底接地](third-person-grounding.md)。

下列片段列出 `footPlant` 的可选字段。

```json
{
  "pelvis": {
    "path": "root/hips",
    "maximumDrop": 0.08,
    "responseSeconds": 0.05
  },
  "alignSlope": true
}
```

`pelvis.path` 指向双腿共同祖先的完整骨骼路径。
该骨骼必须支持独立的平移、旋转和缩放。
求解器按两脚可达距离选择较大的下沉量。
世界竖直位移转换到骨盆父节点坐标后应用。

| 字段 | 范围 | 默认值 |
| --- | --- | --- |
| `maximumDrop` | 大于 0 且至多 0.3 米 | 0.08 米 |
| `responseSeconds` | 0.001 至 0.5 秒 | 0.05 秒 |
| `alignSlope` | 布尔值 | `false` |

响应时间是下沉与回升的指数平滑时间常数。
脚部接触时可按静态表面法线旋转脚踝。
有效坡度由角色的最大坡度限定。
双骨求解将目标限制在两段骨长允许的范围内。

## 朝向绑定

动画图顶层的 `lookAt` 使用第 1 版配置。
角色头部、眼睛或独立装置均可按路径指定朝向骨骼。
目标可用模型空间点 `targetModel` 或场景节点 `targetNode`。
两者选择一项，场景节点取其世界坐标原点。

```json
{
  "lookAt": {
    "schemaVersion": 1,
    "targetNode": "focus",
    "bones": [
      {
        "path": "root/hips/spine/head",
        "localForward": [0, 0, 1],
        "maxAngleDegrees": 45,
        "weight": 0.8
      }
    ]
  }
}
```

`bones` 包含 1 至 16 条不同的骨骼路径。
数组按声明顺序求值，多级朝向通常从父骨开始。
`localForward` 是非零的局部前向向量。
目标与骨骼重合时保留当前朝向。

`maxAngleDegrees` 取 0 至 180 度，默认 45 度。
`weight` 取 0 至 1，默认 1。
求解器在父节点坐标系内先限制夹角，再乘以权重。
目标节点暂缺时跳过朝向，并在观测中记录其标识。

## 弹簧链与观测

第 1 版 `springBones` 让胶囊体跟随指定的躯干骨骼。
弹簧链读取完成朝向修正后的姿态，以 120 赫兹积分。
模型或骨链锚点位移超过 `resetDistance` 时重置积分历史。
该距离取 0.1 至 10 米，默认 0.75 米。

启用观测后可按场景节点查询本次求值结果。
`footPlantObservation` 提供双脚接触和可选的 `pelvisDrop`。
`lookAtObservation` 提供目标和逐骨角度。
`springBoneObservation` 提供重置标志、子步数和胶囊净距。

## 验证入口

`AzurePosePostProcessTests` 覆盖物理接地和独立朝向。
`AzureAnimationPoseTests` 覆盖足底约束和弹簧动力学。
`AzureGameplayPresentationTests` 覆盖动画和音频的展示生命周期。
