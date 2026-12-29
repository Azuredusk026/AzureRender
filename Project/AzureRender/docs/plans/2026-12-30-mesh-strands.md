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

## 资料与取舍

[大侠 TA 的演示](https://www.bilibili.com/video/BV1pHSgzkEZ7/)提供抚摸、毛色和耳缘放大的观察方法。
这里以 Blender 曲面承载毛根，方便在关卡内移动和更换网格。
[AMD TressFX](https://gpuopen.com/tressfx/) 与 [Epic 的毛发性能说明](https://dev.epicgames.com/documentation/en-us/unreal-engine/groom-scalability-and-performance-with-unreal-engine)区分模拟、插值和可见毛发成本。
[SIGGRAPH 2025 演讲](https://www.youtube.com/watch?v=jSE1XXBEK-w)介绍实时游戏的毛发绘制取舍。
[Marschner 等人的测量与模型](https://www.cs.cornell.edu/~srm/publications/SG03-hair-abstract.html)解释纵向偏移和多峰反射。
[Chiang 等人的研究](https://disneyanimation.com/publications/a-practical-and-controllable-hair-and-fur-model-for-production-path-tracing-1/)讨论制作中对毛色和散射的控制。
实时方案采用近似双峰和背光，完整路径积分超出本次范围。
[McGuire 与 Bavoil](https://jcgt.org/published/0002/02/09/)说明固定内存的加权透明合成和颜色误差。
以上资料用于原理与观察方法。工程资产与管线独立制作。
