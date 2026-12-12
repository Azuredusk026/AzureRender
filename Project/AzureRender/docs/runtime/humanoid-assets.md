# 人形与米尺场地资产

## 选型与用途

信使采用 Quaternius 的[通用人形基模](https://quaternius.com/packs/universalbasecharacters.html)。
衣装选自[模块化服装](https://quaternius.com/packs/modularcharacteroutfitsfantasy.html)。
移动与跳跃选自[动作库一](https://quaternius.itch.io/universal-animation-library)。
转身选自[动作库二](https://quaternius.itch.io/universal-animation-library-2)。

四个资源包分别采用 [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)。
制作方可修改网格、重定向动作并随工程分发成品。
应用负责选择模型、动作与弹簧参数。
工具负责生成蒙皮、材质、骨骼路径和来源清单。

头颈、眉眼与发髻来自女性标准人形。
服装由护肩、外套、护腕、腰带、长裤和靴子组成。
制作工具重新配色，并生成围巾、五束马尾和两片衣摆。
网格来源和许可见[镜像清单](https://github.com/marginsystems/the-lost-storm/blob/3b798dd4e01ceb52b740c22d04159b9099a36f50/ASSETS.md#L88-L93)。

## 人形重映射契约

[骨骼映射](../../tools/humanoid_contract.py)读取第一版 `rig.json` 的 `bones`。
每个语义关节指向从模型根开始的完整路径，路径分隔符为 `/`。
必填项为髋、脊柱、头部，以及左右上臂、前臂、手、大腿、小腿和脚。
胸、颈、肩和脚趾可按骨架补充。路径必须唯一，允许中间存在辅助关节。
映射在采样前检查链方向、缺失节点、重复关节和循环引用。

[重定向工具](../../tools/retarget_animation.py)使用成对的 `--source-rig` 与 `--target-rig`。
源路径沿采样器的父节点链解析，目标路径沿 glTF 子节点链解析。
两套骨架使用 Y 轴向上、正缩放和正交绑定轴，输入节点采用分解变换。
每个姿态使用源骨骼相对绑定姿态的世界旋转增量。
该增量作用于目标绑定轴，再转换到目标父关节的局部空间。
左右腿总长的比值决定垂直位移比例。水平位移归控制器所有。
输出报告保留映射、目标索引、缩放和循环端点误差。

## 生成与校验

在 `Project/AzureRender` 目录执行下列命令。
验证环境使用 Python 3.11.9、NumPy 2.4.6 和 Pillow 13.0.0。
解码器使用 Node.js 24.22.2。
首次生成需要访问 GitHub 和 npm。

```powershell
$run = python -B tools/artifact_cleanup.py --new-run humanoid-showcase --planned-bytes 157286400
python -B tools/humanoid_showcase/build.py $run --solid-sole
python -B tools/humanoid_showcase/verify.py (Join-Path $run solid)
```

[生成器](../../tools/humanoid_showcase/build.py)读取提交 `a13247003fc836811279f461ac389dd996d5c21e`。
该提交的 `Core3CShowcase` 提供骨架、动作和脚部配置。
[输入清单](../../tools/humanoid_showcase/sources.py)固定了各网格和解码器的摘要。
摘要不符时停止生成，并报告输入路径。

解码器取自 [meshoptimizer 0.24.0](https://www.npmjs.com/package/meshoptimizer/v/0.24.0)。
运行目录保留其 MIT 许可和临时解码数据。
成品包含解压后的网格和内嵌纹理。
生成目录中的 `ASSET-SOURCES.json` 记录来源和成品摘要。

使用 `--solid-sole` 时，成品写入 `solid/`。
硬底靴由踝骨和趾骨共同驱动，鞋帮逐渐恢复腿部权重。
使用默认参数时，工具保留原鞋帮权重，成品写入 `out/`。
两套资产可用于验证脚底采样范围。

## 接入约定

`assets/courier.glb` 以米为单位，Y 轴向上，Z 轴朝前。
角色控制器负责水平位移和跳跃高度。
模型按站立、行走、奔跑、起跳、腾空、落地、左转、右转排列片段。
片段索引依次为 0 至 7。

工程引用模型后，将 `rig.json` 中的 `springBones` 与 `footPlant` 写入动画图。
`clips` 对应动画图的 `states`，`locomotion` 提供步速与周期。
`bones` 列出 22 个标准部位的完整节点路径。
角色包含 65 根主体骨骼和 13 根附属骨骼。

| 部位 | 锚点 | 段数 | 刚度 | 阻尼 | 惯性 | 半径 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 马尾 | `Head` | 4 | 75 | 13 | 0.57 | 42 毫米 |
| 左衣摆 | `pelvis` | 3 | 110 | 17 | 0.34 | 25 毫米 |
| 右衣摆 | `pelvis` | 3 | 110 | 17 | 0.34 | 25 毫米 |

头部和背部的两个胶囊体约束马尾。
骨盆和双腿的三个胶囊体约束衣摆。
瞬移重置距离为 0.72 米。
附属骨骼的局部重力向量为 `[0, -2.6, -0.85]`。

脚部逆向运动学使用大腿、小腿、踝骨和趾骨。
脚底采样要求踝骨与趾骨的合计权重至少为 0.57。
采样高度带为 35 毫米，地面探测距离为 0.32 米。
单次校正上限为 0.28 米。

## 场地尺寸与采样

场地使用 `assets/metric.gltf` 的闭合单位盒。
三轴缩放分别等于长、高、宽的一半。
默认顶面覆盖 14 米乘 27 米，主格边长一米。
相邻刻度间隔十厘米。
默认缩放为 `[7, 0.19, 13.5]`。
其他尺寸使用 `--size 8 0.2 24` 一类参数指定三轴全长。
此例对应的节点缩放为 `[4, 0.1, 12]`。

每面按物理长度展开纹理，每米重复一次。
内嵌贴图边长为 512 像素。
缩小过滤采用 `LINEAR_MIPMAP_LINEAR`，枚举值为 9987。
加载器请求生成十级纹理，最小级为一个像素。

## 验证范围

[校验工具](../../tools/humanoid_showcase/verify.py)检查文件摘要、骨架和蒙皮权重。
工具逐通道对照八个片段的关键帧，覆盖 341 个采样时刻。
工具还会验证六个箱面的纹理尺寸和缩小过滤方式。

模型含 19,840 个顶点和 20,936 个三角形。
按绑定姿势计算，每只硬底靴有 98 个脚底采样点。
默认权重下每只靴子有 74 个采样点。
实际接地误差与附属骨骼动态表现以工程回放为准。
