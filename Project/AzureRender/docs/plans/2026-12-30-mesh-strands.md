# 网格毛发与暮林小熊猫

> 工作线起点为 `855eab2d3`。使用共享主干与 Windows Vulkan。

## 交付与检查

| 阶段 | 交付物 | 检查 |
| --- | --- | --- |
| S1 | 可编辑 Blender 网格、毛色、长度和梳向。原生网格采样与参数契约 | 面积分布、曲面法线、遮罩、非法输入、实际导入和独立短绒夹具 |
| S2 | RenderGraph 引导丝、缎带绘制和透射合成 | 角色与非角色、关节约束、动态输入、遮挡、重开与同步 |
| S3 | 交互工程、Windows 试玩、连续镜头和同机位拆解 | Player 回放、实机原图、帧耗时、移动目录与完整解码 |

主机位目标为 1920 × 1080、262,144 根、2,560 条引导丝。
最高档测试 524,288 根。测量预算为 CPU 8 ms、GPU 16.6 ms。
把录制时间步与运行耗时分开统计。近景检查耳缘、眼周与尾部遮挡。
同一版本按[协作流程](../development-workflow.md)安排调度和回归。

## 模块边界

网格节点上的 `azure.mesh-strands` 由反射注册表校验。
静态 glTF 按面积布根。根位置跟随节点及父级变换。
美术可选择写入线性毛色、毛长遮罩和局部梳向。
无控制层的网格支持统一色和法线生长。首期面向短绒和刚性部件。
角色造型、场景、毛色、镜头及输入编排属于项目。

`AzureRenderFeatures` 依赖现有资产格式、RenderGraph 与 RHI。
每个视图持有设备缓冲与管线。准备线程冻结帧参数。
图录制只读取该次快照。提交成功后才推进模拟历史。
视口资源随尺寸更换。宿主等待在途帧后逆序卸载。
缺失几何、无有效面积和设备不支持时给出具体诊断。
第二种用法为独立物件表面的短绒，使用相同特性注册入口。

## 阶段记录

S1 的 Blender 制作文件在独立目录重新导出，7 个 GLB 的摘要均与[资产清单](../../projects/ember-grove/authoring/assets.json)一致。
Release 调度 #16380 通过 `StrandGroom`、`StrandAssets` 与两项模块边界检查。
受管记录位于 `build/runs/20261230-014308-strand-studio-a908b0/logs`。
`strand-core.xml` 保留非法索引异常类型的首次断言失败，复测记录为 `strand-physics-check.xml`。

S2 使用[原生渲染特性](../runtime/mesh-strands.md)实现短绒。调度 #16411 完成 Release 构建，#16427 在 Player 运行时启用 Vulkan 同步校验。角色三组引导丝先于缎带执行，透明合成先于时序重建。场景卸载后分配器计数归零。

调度 #16428 在 Release 构建中运行 19 项关联检查，全部通过。记录见 `logs/strand-depth-check.xml`。范围包括布根、资产、快照、生产计算着色器、只读深度、屏幕后处理、界面、编译器与模块边界。另有一项检查试玩工程的场景。

调整附件格式前，两个四通道半精度目标合计每像素占 16 字节，其中第二个目标只使用两个通道。第二目标使用 RG16F 后合计 12 字节。

调度 #16409 与 #16427 的格式对照固定工程、四个毛发着色器和三个镜头。三张 1920 × 1080 原图的最大 RGB 通道差均为 0。记录见 `plates/c1/comparison.json`。这组比较只检验格式，实际运行的颜色权重还会随可见生长面调整深度区间。

[视口指针](../runtime/viewport-pointer.md)通过节点服务发布归一化坐标、滚轮和按压。调度 #16428 检查了界面控件对拖动的占用，#16455 用角色回放验证抚摸与环绕。调度 #16477 在同一进程中往返绒面与角色关卡两次。

S3 的[试玩工程](../../projects/ember-grove/README.md)使用八个 Blender 导出文件。独立样件不使用角色脚本。制作校验、连续帧、换关与发布检查见[实机验收](../acceptance/strands/2026-12-30-ember-grove.md)。

## 资料与取舍

[毛发演示](https://www.bilibili.com/video/BV1pHSgzkEZ7/)提供抚摸、毛色和耳缘放大的观察方法。
[TATeach 体验页](https://tateach.com/detail.html?id=groom-fur&from=all)说明如何区分抚摸和环绕。示例按鼠标落点选择手势，并提供特写时的强制环绕键。
这里以 Blender 曲面承载毛根，方便在关卡内移动和更换网格。
[AMD TressFX](https://gpuopen.com/tressfx/) 与 [Epic 的毛发性能说明](https://dev.epicgames.com/documentation/en-us/unreal-engine/groom-scalability-and-performance-with-unreal-engine)区分模拟、插值和可见毛发成本。
[TressFX 开发指南](https://gpuopen.com/download/TressFX5.0_DeveloperGuide.pdf#page=9)介绍引导丝与跟随丝的分工。工程让每根毛绑定两条引导丝，切换密度时沿用绑定关系。

### 动力学与着色

[位置约束求解](https://matthias-research.github.io/pages/publications/posBasedDyn.pdf)和[不可伸长的毛发链](https://matthias-research.github.io/pages/publications/FTLHairFur.pdf)说明如何控制粒子间距。短绒只求解两个活动点。每个子步修正两节长度与根部半空间，最后从根到梢依次投影。实测同时检查长度与松手后的回弹。

[Frostbite 课程录像 44 分 26 秒起](https://www.youtube.com/watch?v=XXT3GZ4dXb0&t=2666s)与[讲义第 28 页](https://www.advances.realtimerendering.com/s2019/hair_presentation_final.pdf#page=28)说明亚像素缎带容易发生断裂。工程扩展覆盖几何，按实际投影宽度计算片元贡献。
[SIGGRAPH 2025 演讲](https://www.youtube.com/watch?v=jSE1XXBEK-w)介绍实时游戏的毛发绘制取舍。
[Marschner 等人的测量与模型](https://www.cs.cornell.edu/~srm/publications/SG03-hair-abstract.html)解释纵向偏移和多峰反射。
[Chiang 等人的研究](https://disneyanimation.com/publications/a-practical-and-controllable-hair-and-fur-model-for-production-path-tracing-1/)讨论制作中对毛色和散射的控制。
实时方案采用近似双峰和背光，完整路径积分超出本次范围。

### 透明与时间稳定性

[McGuire 与 Bavoil](https://jcgt.org/published/0002/02/09/)说明固定内存的加权透明合成和颜色误差。
[Münstermann 等人](https://momentsingraphics.de/I3D2018.html)说明对数变换能把透射率的连乘转为累加。当前实现对透明度 `a` 累加 `-log2(1-a)`，以 `exp2(-sum)` 还原整体透射。颜色用深度加权均值估计，未重建深度矩。

[时序抗锯齿综述](https://diglib.eg.org/items/cfa6a05c-53b3-4ee1-979d-48abc6225f6b)区分采样累积与历史校验。工程复用主场景的时序重建，未为每根毛输出独立运动向量。静止耳尖对照检查细边波动。抚摸、风场和相机运动还要结合连续画面观察。

以上资料用于原理与观察方法。工程资产与管线独立制作。
