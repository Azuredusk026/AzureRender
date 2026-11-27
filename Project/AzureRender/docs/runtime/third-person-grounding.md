# 第三人称足底接地

动画图通过 `footPlant` 启用可选足底接地。配置使用版本一，要求已有步态采样。两条腿各绑定大腿、小腿和脚踝，并设置脚底点。脚跟和脚趾绑定按模型需要提供。

每个动画片段用左右相位区间描述接触时机。

## 支撑与摆动

角色由物理解算确定接地及根节点运动。接地时，腿部解算以世界空间锚点保持支撑脚。超出校正距离时释放锚点，并按释放时长衰减。一个片段的接触区间可跨循环末端。

`soleFootprint` 依据关节权重与绑定姿态选取鞋底顶点。配置填写最小权重、鞋底高度带和支撑脚抬升上限。可在 `swingClearance` 中填写摆动抬升上限、探测半径及坡度上限。

`stepAware` 缺省为 `false`。启用后，从鞋底最低点及四个轮廓极点向下查询静态地面。法线和角色跨步高度共同限制命中。前向探测范围受探测半径限制，单帧预抬上限为 12 毫米。

角色腾空、锁脚或瞬移时清除前帧探测数据。

| 可选设置 | 缺省值 |
| --- | ---: |
| `acquire` | 0.62 |
| `release` | 0.43 |
| `releaseSeconds` | 0.075 秒 |
| `maximumCorrection` | 0.30 米 |
| `probeDistance` | 0.15 米 |
| `overreachReleaseSeconds` | 0 秒 |

## 本地回放

`tools/test_third_person_grounding.py` 生成两种原创庭院地形。参数 `--terrain ramp` 选择坡面，`--terrain platform` 选择平顶台阶。每种地形使用同一 Player 生成摆动清除开关组，各 430 帧。

`AzureThirdPersonGroundingProbe` 根据原始模型、动画图与运行报告重建鞋底顶点。将输出保存为每组的 `geometry.csv`，再运行 `tools/verify_third_person_grounding.py`。收据保存运行命令、配对轨迹及关键帧。平顶台阶第 364 帧的下降接地由操控线跟踪。

[主线验收收据](../acceptance/p6/evidence/2026-11-28/optional-foot-grounding-mainline.json)
