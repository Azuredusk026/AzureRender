# 莱万汀体表原生底色

联合可玩工程通过角色材质槽绑定 `candidate:/linear-display-materials/material-0.azurematerial`。
材质的 `baseColorFactor` 使用 `M_actor_laevat_body_01` 的原生底色 `[1, 1, 1, 1]`。
轮廓光原点绑定到实际角色骨骼 `Bip001_Pelvis`。

## 生产入口

`$source` 指向受保护的联合可玩工程。
`$output` 指向独立生成目录。

```powershell
$materials = 'examples/endfield-atrium/production-materials'
$privateAssets = 'assets_private/laevat_skinned/production-assets'
$animationAssets = 'examples/endfield-atrium/production-animations'
python -B tools/endfield_native/prepare_atrium_controls.py $source $output --rear-floor --material-source $materials --asset-source $privateAssets --asset-source $animationAssets
```

体表沿用已有底色贴图。
同一生产工程可使用[蒙皮发影](laevat-skinned-hair-depth.md)与[脸部遮罩预制层级](laevat-face-mask-mips.md)。

## 固定机位

第 10401 帧使用 2560×1440 画幅及原生角色颜色阶段参考。
误差按像素的最大 RGB 通道差计算。
表内两组数字依次对应底色 `[0.98, 0.93, 0.89, 1]` 和原生底色 `[1, 1, 1, 1]`。

| 区域 | 像素数 | 平均色阶差 | 超过一色阶的像素数 | 峰差 |
| --- | ---: | ---: | ---: | ---: |
| 全体表 | 47,458 | 4.82 / 2.28 | 45,931 / 17,985 | 114 / 115 |
| 体表内区 | 28,966 | 4.30 / 1.46 | 28,783 / 10,957 | 41 / 44 |
| 体表边缘 | 18,492 | 5.64 / 3.57 | 17,148 / 7,028 | 114 / 115 |

45,691 个变化像素均位于体表遮罩内。
同机位的脸部、虹膜和体表遮罩外通过零像素差复验。
体表局部峰差继续按原作画质门槛验收。

## 随动回放

RTX 4060 按 60 Hz 定步执行 515 帧和 109 个操作。
底色配对和材质类别诊断共用角色、相机、动画和关卡轨迹，八项逐帧字段一致。
9 个关键帧的虹膜及脸部和发束内区逐像素一致。
衣料内区在第 360 帧 (517, 231) 和第 478 帧 (430, 79) 分别有 1 和 3 色阶差。
内区使用每个像素及其 3×3 邻域均为同一类别的掩膜。

第 381 帧两个登记坐标框分别有 18 和 23 个变化像素。
类别图显示两个框均无脸部和发束像素，变化点包含颈肩肤色及混合边缘。
正式配对保留全部边缘差量和逐点分类。

## 衣料边缘滤波

关闭泛光和屏幕空间反射后，两处衣料像素继续相差 1 和 3 色阶。
再关闭边缘抗锯齿，两处差量均为零。
同条件下，第 360、381 和 478 帧的全部已分类脸部、虹膜、发束和衣料像素逐像素一致。
正式画面使用场景的抗锯齿、泛光和反射设置。

## 收据

14 项装配测试通过。
批次 3841、3842、3843 的回放均完成，缓冲与图像在卸载后归零。
[结构化收据](evidence/2026-12-02/laevat-body-native-base.json)记录材质摘要、固定机位、保护分类与滤波对照。
运行目录为 `build/runs/20261202-211259-laevat-body-native-base-revalidation-be0e02/`，实际生产入口为该目录的 `project/playable.azureproject`。
