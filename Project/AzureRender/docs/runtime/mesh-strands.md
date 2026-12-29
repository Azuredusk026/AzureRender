# 静态网格毛发

`mesh.strands` 在 `character` 场景的透明阶段绘制短毛和细绒。每个挂载节点对应一个刚性生长面。节点和父级可以移动、旋转和缩放。骨骼蒙皮、形态键、任意碰撞体以及毛发向场景投射的独立细丝阴影超出当前范围。

## 接入场景

在关卡的 `renderSettings.featureIds` 中启用 `mesh.strands`。选择使用单采样深度的抗锯齿方式，示例使用[时序重建](temporal-antialiasing.md)。给带 `resourceId` 的网格节点添加以下组件即可生成蓝色短绒。

```json
{
  "azure.mesh-strands": {
    "type": "azure.mesh-strands",
    "version": 1,
    "data": {
      "capacity": 131072,
      "guides": 1024,
      "groomMap": false,
      "length": 0.118,
      "diameter": 0.0044,
      "tint": [0.08, 0.24, 0.57],
      "tipTint": [3.0, 2.2, 1.5]
    }
  }
}
```

完整关卡见[绒面样件](../../projects/ember-grove/assets/swatch.azurelevel)。[小熊猫](../../projects/ember-grove/assets/grove.azurelevel)在头部、身体和尾巴使用三组独立毛根，眼球与口鼻沿用不透明深度。控制图及制作方式见[Blender 网格制作](../../projects/ember-grove/authoring/README.md)。

## 参数

| 作用 | 字段 | 约定 |
| --- | --- | --- |
| 布根 | `capacity`、`guides`、`seed`、`groomMap` | 修改后重载场景。单节点上限为 524,288 根毛、8,192 根引导丝 |
| 预算 | `density`、`segments` | 可见密度 0 至 1，缎带 2 至 8 段。密度为 0 时跳过该节点 |
| 形状 | `length`、`diameter`、`clumping` | 局部米制参考长与根部直径，成簇强度 0 至 1 |
| 动力学 | `wind`、`stiffness` | 世界空间风向与强度，回弹刚度 0 至 1 |
| 交互 | `brush`、`brushRadius` | 从左上角起算的归一化横纵坐标与压力。半径以视口高度为单位 |
| 颜色 | `tint`、`tipTint`、`rootShade` | 线性固有色乘数、毛梢额外乘数与根部亮度 |
| 光照 | `specular`、`transmission`、`roughness` | 双峰高光强度、背光透射强度、纵向粗糙度 |
| 观察 | `view`、`reveal` | 0 最终、1 引导丝、2 固有色、3 漫反射、4 世界切线。显示范围由 0 向 1 展开 |

每个视图最多挂载 64 个节点，毛根总容量上限为 2,097,152。组件字段、版本及范围由[渲染组件注册](../../src/runtime/RenderComponentRegistration.cpp)统一校验。更换网格资源或拓扑参数时需重载，运行时仅发布已经变化的控制值。前一帧的快照保持有效。

## 从曲面到屏幕

[毛根采样](../../src/render/features/strands/StrandGroom.cpp)按三角形面积分配低差异序列。关闭控制图时沿曲面法线生长。开启时先在每个顶点解码本地梳向，再做重心插值。完全遮罩与退化面不参与采样。

每根毛保存两个邻近引导丝的编号和混合权重。空间索引按位置查找候选，法线差异用于降低跨面耦合。密度切换取同一分布的前缀，毛根及引导丝绑定保持稳定。

[模拟着色器](../../shaders/features/strands/strand_guide.comp)以 120 Hz 推进两节 Verlet 链。长度投影约束两节长度，根部切平面限制毛干向内弯曲。抚摸在屏幕空间按距离和朝向衰减，复杂遮挡需要项目另做命中判断。时间倒退、大于 100 ms 的中断和布局变更会重置历史。

[缎带顶点着色器](../../shaders/features/strands/strand_ribbon.vert)把两节链插值为平滑曲线，构造面向相机的变宽缎带。使用两盏方向光、环境项、根部压暗、沿毛干偏移的反射与内部返回双峰，以及背光透射。该着色是实时近似，光源范围和散射模型见[研究记录](../plans/2026-12-30-mesh-strands.md)。

[片元着色器](../../shaders/features/strands/strand_ribbon.frag)按横向像素覆盖估计透明度。RGBA16F 附件累加加权颜色，RG16F 附件累加权重和负对数透射率，所有生长面使用同一份场景深度。[合成遍](../../shaders/features/strands/strand_resolve.frag)还原整体透射率和预乘色。加权颜色在多层异色重叠处存在近似误差。

颜色权重偏向视线前方的毛梢。每个生长面取前 128 个稳定毛根估计深度区间，所有可见生长面共享区间。近远范围退化时关闭深度偏置。透射率根据每根毛的覆盖率累积，独立于颜色权重。

## 资源与检查

每个毛根占 48 字节。每条引导丝使用 48 字节静态数据及两份 64 字节模拟状态。两个全分辨率附件合计每像素 12 字节。1920 × 1080 时约 23.7 MiB，另有视图、网格和后期资源。

特性需要计算着色器、RGBA16F 与 RG16F 颜色附件及单采样深度。附件格式能力见 [Vulkan 格式表](https://docs.vulkan.org/spec/latest/chapters/formats.html)。

视图拥有缓冲、管线和帧槽描述符，缩放时重建与尺寸相关的对象。RenderGraph 声明计算写入、顶点读取、附件访问和片元采样。提交成功后推进历史，放弃录制时丢弃候选。

`AzureRender.StrandGroom` 和 `AzureRender.StrandAssets` 检查采样、控制图及真实网格。`AzureRender.StrandFrame` 验证固定步长与快照。`AzureRender.StrandPhysics` 在 Vulkan 同步校验下运行生产计算着色器，读回中点和毛尖比较不同呈现频率、风场、按压和释放。
