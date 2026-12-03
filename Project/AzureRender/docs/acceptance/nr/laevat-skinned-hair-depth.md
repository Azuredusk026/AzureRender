# 莱万汀蒙皮发影前置深度

联合可玩工程为 `M_hairshadow_common_04` 配置脸部乘色接收和最近层前置深度。
角色材质槽绑定 `candidate:/linear-display-materials/material-10.azurematerial`。
发影使用实际可玩模型中的 `S_actor_laevat_hairshadow_01_lod0`。
网格包含 444 个索引，连接含 313 个关节的蒙皮，沿用可玩角色的原生移动动画。

## 生产入口

`$source` 指向受保护的联合可玩工程。
`$output` 指向独立生成目录。

```powershell
$materials = 'examples/endfield-atrium/production-materials'
$privateAssets = 'assets_private/laevat_skinned/production-assets'
$animationAssets = 'examples/endfield-atrium/production-animations'
python -B tools/endfield_native/prepare_atrium_controls.py $source $output --rear-floor --material-source $materials --asset-source $privateAssets --asset-source $animationAssets
```

乘色材质采用 `receiver: "face"` 与 `depthPrepass: true`。
服饰和脸部的生成参数见[服饰三透明深度](cloth03-production-depth.md)与[脸部遮罩预制层级](laevat-face-mask-mips.md)。

## 固定机位

第 10401 帧用于核对固定机位。
固定工程的关卡和材质输入保持相同，当前 Release Player 的 2560×1440 采集与留存固定基准字节一致。
发影片元历史登记的坐标 (1303, 230) 在原生角色颜色阶段参考下仍有 18 色阶差。
完整回放附件在同点的峰差为 105 色阶，收据记录两种参考的来源和色值。

## 随动回放

批次 3828 在 RTX 4060 上执行两组 515 帧回放，使用 960×540 画幅、60 Hz 定步和 109 个操作。
两组均启用脸部接收，唯一材质字段差异为 `depthPrepass`。
相机、遮挡状态、角色状态、动画采样和关卡重开逐帧一致。

12 个关键帧中有 5 帧出现差量，单帧最多变化 25 个像素，峰差为 29 色阶。
6 个近距转镜样本的头部框外逐像素一致。
留存的虹膜、肤色、发束、衣料及背部保护框逐像素一致。
两组的缓冲和图像计数在卸载后均为零。
动态原作画质继续使用同姿态、同机位和同照明的参考验收。

## 收据

12 项装配测试通过，覆盖发影材质配置与来源字段缺失时的处理。
[结构化收据](evidence/2026-12-02/laevat-skinned-hair-depth.json)记录材质摘要、固定帧、关键帧图像及逐帧计时文件。
运行目录为 `build/runs/20261202-193835-laevat-skinned-hair-production-8822cf/`，实际生产入口为该目录的 `project/playable.azureproject`。
