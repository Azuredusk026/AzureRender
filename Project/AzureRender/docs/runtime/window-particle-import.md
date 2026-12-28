# 窗景粒子导入

`uiPresentation.scenery.particles` 按窗景键配置。
每个窗景用材质名选择发射器，再以源着色器名校验。
发布顺序为天空选择器、透明表面、粒子池、静态裁剪。
同一窗景使用网格粒子后，天空中对应的程序粒子类型归零。
未配置的窗景沿用天空预设。

```json
{
  "Winter": {
    "duration": 60,
    "gravity": [0, -9.81, 0],
    "maximumBurst": 48,
    "materials": {
      "Drift": {
        "shader": "Example/Particles",
        "texture": "_MainTex",
        "composite": "alpha"
      }
    },
    "overlays": {
      "Ice": {
        "shader": "Example/Translucent",
        "texture": "_MainTex",
        "opacity": 0.65
      }
    }
  }
}
```

## 发射和几何

- 源模式 0 生成面向相机的四边形，模式 4 解码源网格、三角索引和 UV。
  发射器沿用原父节点变换。重力使用当地坐标，单位为长度每秒平方。
- 常量发射率按寿命和最大粒子数确定池容量。
  非匀速发射率按无权重三次 Hermite 曲线积分，在累计量跨过整数时分配时点。
  单条曲线至多 256 个时点，运行时按时间表回放。
- 爆发读取起点、重复次数、间隔与发射组数。
  支持确定性的死亡子发射器，继承父级发射中心、速度范围和飞行时长。
  `maximumBurst` 限制每组粒子数量。每组池上限 4096 个节点，全部窗景最多 16384 个槽位。
- 透明叠层保留网格、主 UV 和源贴图，随选择器显隐。
  `texture` 指定本地 PNG 属性，`tint` 缺省为 `_BaseColor`。
  `composite` 支持 `alpha` 和 `additive`。`emission` 启用源发光颜色。
- 颜色使用源线性顶点颜色和起始颜色。自定义常量向量第一组按顺序乘入 `COLOR_0`，
  取值 0 至 1，缺省分量为 1。第二组以两个分量写入 `TEXCOORD_1`。
  关闭的向量组保留网格原始属性。非恒定或超出维度的自定义输入会触发诊断。

## 时钟与近似条件

`duration` 为发射周期，单位为秒。
`clock` 为真时，要求同名音效序列的时长一致。
发布的第一个粒子节点持有 `Cycle` 动画，其他节点读取它的采样时间。
脚本按序列经过时间更新归一化参数 `Phase`。
终点标记在本轮触发，随后相位回零。静音的独立窗景仍可单独推进。
临时演出结束后恢复用户窗景和原序列位置。

`pulse` 由三个局部缩放振幅组成，`_Speed` 作为每秒相位变化量。
`bend` 把 `_Length` 和 `_DotScale` 的比值用于转角摆幅。
尺寸和透明度以起止包络近似，旋转采用周期拟合，速度限制采用指数衰减。
发光点与附属粒子共用发射时钟。源轨迹带、完整图形着色器的中间表达式和高阶随机过程仍需单独对照。

## 复核

运行 `tests/importers/unity/test_unity_window_particles.py` 核对发布、故障回滚与二进制顶点属性。
`tests/importers/unity/check_particle_clock.lua` 核对视听联动、单独切景、恢复和周期终点。
实际接入应使用带 `azure.particle-emitter` 的原生运行时，并在发布前确认所有源引用命中。
