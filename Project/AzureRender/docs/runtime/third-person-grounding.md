# 第三人称足底接地

动画图通过 `footPlant` 启用可选足底接地。配置使用版本一，要求已有步态采样。两条腿各绑定大腿、小腿和脚踝，并设置脚底点。脚跟和脚趾绑定按模型需要提供。

每个动画片段用左右相位区间描述接触时机。

## 屈膝约束

`footPlant.bendLimits` 是可选对象。
省略时沿用锚点距离和腿链可达性检查。
启用后，接触检查还会读取当前混合姿态。
两段腿骨完全伸直时的屈膝角为零度。

| 字段 | 单位 | 范围 | 默认值 |
| --- | --- | --- | --- |
| `minimumDegrees` | 度 | 0 至 60 | 8 |
| `maximumCorrectionDegrees` | 度 | 0.1 至 90 | 12 |
| `correctionDegreesPerSecond` | 度每秒 | 1 至 3600 | 300 |
| `anticipationSeconds` | 动画片段秒数 | 0 至 0.12 | 0 |
| `swingPreviewSeconds` | 摆动脚前向探测秒数 | 0 至 0.2 | 0 |

每条腿按骨长和屈膝范围计算可用的髋踝距离。
速率约束作用于支撑目标相对混合姿态的修正量。
新接触超出距离范围时推迟锁定。
已有接触越界时，从上一帧实际偏移开始释放。

鞋底和脚踝分别按最大修正距离检查。
启用预判后，接近落地的摆动脚可提前查询支撑坡面。
探测方向取角色相对支撑面的水平速度。
前移量受探测距离限制。

预抬高度同时受屈膝速率和摆动净空上限约束。

`swingPreviewSeconds` 用于已启用摆动净空的腿链。
正值按相邻采样的脚底位移，估计下一段水平扫掠。
先扣除支撑面的运动，再按髋踝距离限制探测范围。
摆动脚前移时检查前方台阶，离地后按屈膝速率释放。

下行时，尚未承重的脚按动画弧线落下。
达到支撑权重的脚可预判短距离回扫。
瞬移、支撑中断或步长异常时清除连续采样条件。
应用示例见[摆动脚预判](../acceptance/nr/atrium-motion-and-lighting.md#摆动脚预判)。

支撑消失后，释放目标受当前屈膝范围约束。
摆动脚的防穿地抬升单独求解。
清空姿态或瞬移时，同步清空双腿历史。

## 支撑与摆动

角色由物理解算确定接地及根节点运动。接地时，腿部解算以世界空间锚点保持支撑脚。超出校正距离时释放锚点，并按释放时长衰减。一个片段的接触区间可跨循环末端。

`soleFootprint` 依据关节权重与绑定姿态选取鞋底顶点。配置填写最小权重、鞋底高度带和支撑脚抬升上限。可在 `swingClearance` 中填写摆动抬升上限、探测半径及坡度上限。

支撑脚的竖直抬升达到上限时，连续可行走坡面可同时约束脚踝的位置和朝向。新接触在胶囊底部的高度带内识别。保持接触期间，解算逐帧复核原静态碰撞体、鞋底净距和腿链可达性。失面或跨缝时重新执行支撑查询，腿链过伸时从已应用的目标开始释放。

`stepAware` 缺省为 `false`。启用后，从鞋底最低点及四个轮廓极点向下查询静态地面。法线和角色跨步高度共同限制命中。常规前向探测范围受探测半径限制，单帧预抬上限为 12 毫米。

跨级抬升先核验胶囊支撑踏面。鞋底采样点从踏面校正位置向候选位置扫掠，并复核上一帧至候选位置的通路。球扫半径为 10 毫米，距离以世界单位计。

球扫受阻且有上一帧鞋姿时，解算按摆动脚的水平位移探测前方踏面。
候选位置受配置的摆动抬升上限约束。
候选须满足腿链可达性、末端鞋底净距以及从上一帧起抬、前移和落位的三段球扫。

前方踏面需要的抬升超出上限时，解算可沿上一帧已通过球扫的鞋姿查询低踏面，验证先落后移或直接通路。通路仍受阻时，在腿链可达性和最大校正距离内限制脚踝的水平推进，并逐帧复核末端净距与移动通路。无有效候选时应用支撑踏面的抬升量。

角色腾空、锁脚或瞬移时清除摆动前向探测数据。

## 锁脚切向校正

`soleFootprint.maximumTangentOffset` 控制世界空间内的最大切向位移。取值为 0 至 0.02 米，缺省为 0。正值允许满权重锁脚沿踏面移开立面。

解算根据踏面和立面法线求切向。候选先通过腿链可达性检查，再复核鞋边、原支撑和鞋底净距。持续锁脚时优先复核已取得的偏移。候选受阻时保留现有锁脚目标。

## 下台阶落地

在 `swingClearance` 中启用 `landingTransfer` 需要同时启用 `stepAware`。
`landingTransfer` 缺省为 `false`。
角色刚离开静态支撑时，依据实际速度和胶囊下方的近处地面准备落地。
仍穿入上层台面的摆动脚可继续抬升。

重新接地后的恢复窗口最长为 85 毫秒。
抬升超过设定上限时，沿角色移动方向寻找可达的鞋底位置。
前移受探测半径限制，最远为 60 毫米，通路由球扫掠检查。
鞋底换面由腿部解算执行。

锁脚、角色根和镜头各自使用原有系统。

| 可选设置 | 缺省值 |
| --- | ---: |
| `acquire` | 0.62 |
| `release` | 0.43 |
| `releaseSeconds` | 0.075 秒 |
| `maximumCorrection` | 0.30 米 |
| `probeDistance` | 0.15 米 |
| `overreachReleaseSeconds` | 0 秒 |

## 本地回放

`tests/python/test_third_person_grounding.py` 生成两种原创庭院地形。参数 `--terrain ramp` 选择坡面，`--terrain platform` 选择平顶台阶。每种地形使用同一 Player 生成摆动清除开关组，各 430 帧。平顶台阶和坡面支持换面参数的单独开关回放。

`AzureThirdPersonGroundingProbe` 根据原始模型、动画图与运行报告重建鞋底顶点。将输出保存为每组的 `geometry.csv`，再运行 `tools/verify_third_person_grounding.py`。收据保存运行命令、配对轨迹及关键帧。

[主线验收收据](../acceptance/p6/evidence/2026-11-28/optional-foot-grounding-mainline.json)

[下台阶落地验收收据](../acceptance/p6/evidence/2026-11-28/landing-transfer-mainline.json)

[连续坡面植足与实景回放收据](../acceptance/nr/evidence/2026-12-04/atrium-planar-foot-continuity-l2.json)

[摆动足分段球扫回放收据](../acceptance/nr/evidence/2026-12-04/atrium-swing-sole-sweep-l2.json)

[锁脚切向校正回放收据](../acceptance/nr/evidence/2026-12-04/atrium-planted-tangent-l2.json)

[109 体自由视角阶段回放收据](../acceptance/nr/evidence/2026-12-04/atrium-free-look-physics-stage-l2.json)

[全装候选环视与回程收据](../acceptance/nr/evidence/2026-12-04/atrium-free-look-full-collision-l2.json)

[109 体补装关卡环视与足端收据](../acceptance/nr/evidence/2026-12-04/atrium-free-look-62c2ed40-l2.json)

[109 体同踏面锁脚与摆动足配对收据](../acceptance/nr/evidence/2026-12-04/atrium-62c2ed40-planted-tangent-pair-l2.json)

[109 体摆动足回退路径复验收据](../acceptance/nr/evidence/2026-12-04/atrium-62c2ed40-swing-sole-recovery-l2.json)

[步态预测提前抬升双关卡验收收据](../acceptance/nr/evidence/2026-12-04/atrium-62c2ed40-swing-forecast-l2.json)

[低踏面续接及释放双关卡验收收据](../acceptance/nr/evidence/2026-12-04/atrium-32d0f858-tread-continuation-l2.json)

终版实景验收使用 109 体碰撞关卡和角色绑定，覆盖 3,562 帧自由跟随、双环视和接地回程。原生复验记录台阶净距、原位与校正脚点、陡坡滑移及开放边缘下落。

[109 体终版联合漫游收据](../acceptance/nr/evidence/2026-12-04/atrium-free-look-932bc000-l2.json)
