# 不透明表面覆盖

分层无光照表面通过 `submission` 声明提交阶段。
缺省值为 `transparent`。
`opaque-overlay` 表达附着表面的加法辐亮度。
表面发光和检视标记可采用该阶段。

```json
{
  "submission": "opaque-overlay",
  "composite": "additive",
  "depthCompare": "less-or-equal",
  "softIntersection": {
    "enabled": false,
    "distance": 1,
    "bias": 0
  },
  "fogMode": "none"
}
```

这些字段属于版本二分层表面的完整配置。
基础输入见[无光照图层](unlit-texture-layers.md)。
非法阶段、混合、深度及雾组合在加载时拒绝。
程序生成材质同样接受运行时合法性检查。

底层几何持有深度、法线和显示变换。
阴影投射由底层几何持有。
覆盖仅向 HDR 颜色附件累加，并关闭深度写入。
颜色附件的透明度通道保持底层覆盖。

覆盖几何通过深度比较接受底层的遮挡。
资产应提供位置一致且具有对应动画的覆盖图元。

主视图在全部不透明表面之后提交覆盖。
后续透明表面可以覆盖这份颜色贡献。
反射读取的不透明快照同样累加覆盖。
覆盖图元按资产索引顺序绘制。

角色表面的独立发光层可以指定 `colorBlendResponse` 为 `attenuate-emission`。
启用角色风格化照明时，每盏接收角色的混色灯按位置、朝向和强度计算权重。
权重为 `w` 时，发光层的辐亮度乘以 `1 − w`。
灯光目标色由底层表面合成一次。多个灯的衰减依次相乘。
该选项要求 `opaque-overlay` 提交阶段，缺省响应为 `none`。

场景雾由主视图按底层深度统一合成。
`fogMode` 为 `none`，由全局不透明合成持有雾。
透明效果的独立雾配置见[场景雾契约](unlit-texture-layers.md)。

顶点颜色、UV、节点透明度及骨骼采用既有输入。
完整材质文档保留提交阶段。
覆盖图元转换见[材质覆盖图元](material-overlays.md)。
实施范围见[阶段计划](../plans/2026-11-03-opaque-surface-overlays.md)。

## 刚性表面的发光动画

`tools/cli/assets/bind_rigid_emission_curve.py` 为指定材质槽生成 RGB 发光动画。
输入模型需包含不透明三角形网格、第一套 UV 及发光贴图。
工具保留源纹理、采样器、底色和节点层级。
贴图 RGB 作为发光颜色，透明度作为覆盖率。

曲线配置指定槽标识、目标动画名及线性 RGB 关键帧。
时间以秒计，从零开始严格递增。
每个通道支持大于一的辐亮度。
下例在一秒内逐渐改变颜色。

```json
{
  "schemaVersion": 1,
  "slot": "name:Glow",
  "clip": "lighting",
  "keys": [[0, [0.05, 0.4, 0.1]], [1, [0.75, 0.05, 0.35]]]
}
```

```powershell
python -B tools/cli/assets/bind_rigid_emission_curve.py --input lamp.glb --curve light.json --output lamp-animated.glb
```

目标文件使用源模型所在目录和格式。
同名动画保留已有通道，新增三个线性透明度通道。
目标动画不存在时，工具创建一个动画。
工程的动画器选定该动画，按其时钟、暂停和循环配置播放。
缺省姿态使用首个关键帧的颜色。

每个命中的网格增加三组发光图元，复用原顶点及索引。
每个刚性实例增加三个子节点，跟随父节点的变换。
原材质负责底色、受光和遮挡，发光由三个加法图层合成。
具有蒙皮、变形目标或独立透明度动画的目标需要对应的变形与可见性绑定。
切回源模型即可恢复原材质和动画。
