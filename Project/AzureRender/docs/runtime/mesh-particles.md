# 网格粒子发射器

`azure.particle-emitter` 版本 1 挂在带 `azure.renderable` 的刚性网格节点上。每个模型提供 1 至 4,096 个独立的 TRS 根节点，按节点顺序占用刚性关节槽。模型需要含动画片段，以便加载器生成刚性关节映射。每个槽位可以共享几何、材质和顶点属性。

## 连续发射

```json
{
  "type": "azure.particle-emitter",
  "version": 1,
  "data": {
    "seed": 8,
    "prewarm": true,
    "rate": 11,
    "lifetime": 26,
    "direction": [0, -1, 0],
    "extent": [6, 3, 0],
    "speedMin": 0.3,
    "speedMax": 0.3,
    "sizeMin": 0.02,
    "sizeMax": 0.04,
    "fadeOut": 0.1
  }
}
```

正值 `rate` 表示每秒发射量。粒子顺序复用固定槽位，满池时替换最早出生的粒子。示例需要 286 个槽位才能覆盖完整寿命。`prewarm` 在首轮补上前一轮仍存活的槽位。

发射中心和运动向量使用局部坐标。非零 `direction` 确定主轴，`extent` 给出横向、纵向和主轴方向的跨度。全零方向使用球形分布。初速可叠加线性速度、加速度、阻力、绕纵轴旋转和连续扰动。

`billboard` 开启时，以相机视线和上向量建立局部朝向。关闭后保留网格朝向。缩放、旋转叠加在绑定姿态上，颜色、纹理与顶点数据由网格材质提供。

## 分批发射

`rate` 设为 0 后，`cycles`、`interval`、`launches`、`count` 依次表示轮数、间隔秒数、每轮发射组数和每组粒子数。轮数、组数和每组数量的乘积应在池容量以内。`period` 为 0 时只执行一次，正值表示按周期重播。周期内应能容纳最后一轮的开始时间，并且周期至少覆盖最长寿命。

父子发射器可共用种子、组序号、`launchRadius`、`launchVelocity`、`launchAcceleration` 和 `launchSpread`。父级按年龄更新弹道。子级设置正值 `flight` 后，每组起点固定在对应飞行时刻。子级的 `delay` 需要包含父级飞行时长。

## 采样和清理

时间默认来自场景呈现时钟。指定 `clockNode` 时，使用目标动画帧首个采样的片段时间，缺少采样列表时读取动画帧时间。未取得时钟时，整池透明。`speed` 先缩放时间，随后减去 `delay`。

`lifetimeMin` 为 0 时采用固定寿命，正值时与 `lifetime` 组成采样范围。`grow`、`shrink`、`fadeIn`、`fadeOut` 分别表示归一化寿命内的尺寸与透明度包络。`pulse` 为三轴振幅，`pulseHz` 为每秒周期数。角度以弧度计，频率以赫兹计。

默认随天空档位按固定槽号抽取四分之一、二分之一或全部粒子，`scalable=false` 可保留完整数量。档位切换只影响取样数量，池的显存容量保持不变。停用发射器会清空可见度。恢复相同时钟和随机种子可重现对应姿态。

导入和共享音效时钟见[窗景粒子导入](window-particle-import.md)。
