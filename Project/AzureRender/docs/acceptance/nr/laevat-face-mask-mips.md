# 莱万汀脸部距离场预制层级

日期为 2026-12-02。验收基线为 `6043689`。
联合工程使用九层 DDS 作为距离场几何遮罩。
DDS 和生产 PNG 的第零层 RGBA 完全一致。
距离场采样启用 `faceSdf.maskSampling: authored-mip`。

## 生产入口

`$source` 指向受保护的联合可玩工程。
`$output` 指向新的工程目录。

```powershell
$materials = 'examples/endfield-atrium/production-materials'
$privateAssets = 'assets_private/laevat_skinned/production-assets'
$animationAssets = 'examples/endfield-atrium/production-animations'
python -B tools/endfield_native/prepare_atrium_controls.py $source $output --rear-floor --material-source $materials --asset-source $privateAssets --asset-source $animationAssets
```

生产脸部材质读取 `Bip001_Head` 的姿态。
待机、行走和跑步片段均提供该关节的旋转。
固定工程使用第 10401 帧的头部参考节点。
角色材质槽绑定 `candidate:/linear-display-materials/material-8.azurematerial`。
遮罩与 `.azmeta` 侧车位于私有来源目录的 `candidate/linear-display-materials/`，材质通过纹理 UUID 读取遮罩。

公共模式约束材质版本、采样标记和遮罩索引。
运行时要求有效的预制层级和线性查表采样器。
使用规则见[双图脸部距离场](../../runtime/dual-face-sdf.md)。

## 持久资产验收

批次 3899 完成公共角色材质与纹理容器两项测试，以及联合工程 30 帧定步烟测。
实际动作覆盖待机、步行、冲刺和松键制动。步行片段 7 与跑步片段 8 的峰值权重分别为 59.1% 和 63.7%。
水平速度达到 3 米/秒，末帧速度为零，待机片段 9 的权重回升至 69.3%。
实际 DDS 九个层级和第零层 RGBA 与验收输入一致，退出时缓冲和图像分配计数均为零。
[持久资产与动作收据](evidence/2026-12-03/laevat-face-sdf-persistent-assembly.json)记录私有资产来源、头部基底、片段权重与关键帧摘要。

## 固定原作机位

批次 `3791` 使用 RTX 4060 和 `2560×1440` 画幅。
固定帧共有 19 个脸部像素变化。
虹膜及脸外区域逐像素一致。
两个嘴角观察点的误差由 41、32 降至 6、9 色阶。

脸部超过八色阶的像素由 424 处降至 423 处。
固定评分采用第 10401 帧参考和冻结脸部遮罩。
服饰三的材质摘要与上一批受检工程一致。

## 实际近景回放

同一 Player 以 60 Hz 定步完成 515 帧和 109 项输入。
角色、动画、镜头和关卡重开与对照逐帧一致。
共有 337 帧产生差量，近距转镜的 96 帧均有响应。
单帧最多变化 90 个像素，最大通道差为 72 色阶。

运行后缓冲和图像计数均为零。
动态原作画质按同姿态、同机位的参考继续验收。
十项装配检查与七项模式检查通过。

## 收据

运行目录为 `build/runs/20261202-173038-laevat-face-mask-production-fad77c/`。
生产入口为该目录内的 `project/playable.azureproject`。
贴图、基底、固定画面与动作结果见[结构化收据](evidence/2026-12-02/laevat-face-mask-mips.json)。
