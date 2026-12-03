# 莱万汀服饰三透明深度

日期为 2026-12-02。验收基线为 `427b99a`。
联合工程通过角色材质槽绑定 `candidate:/linear-display-materials/material-3.azurematerial`。
材质配置为服饰三写入透明深度，比较规则为 `less-or-equal`。

## 生产入口

`$source` 指向受保护的联合可玩工程。
`$output` 指向新的生成目录。
生成后可用常规 Player 打开 `playable.azureproject`。

```powershell
$materials = 'examples/endfield-atrium/production-materials'
$privateAssets = 'assets_private/laevat_skinned/production-assets'
$animationAssets = 'examples/endfield-atrium/production-animations'
python -B tools/endfield_native/prepare_atrium_controls.py $source $output --rear-floor --material-source $materials --asset-source $privateAssets --asset-source $animationAssets
```

批次 3781 的回放输出与同条件对照共用场景、资产和机位。
两个工程的文件差集为服饰三材质。
材质差集为 `blendDepth` 对象。

## 固定机位

固定输入沿用原作第 10401 帧的机位。
Release Player 捕获 2560×1440 画面。
输出与归档批次 3099 的合格独占内区候选逐字节一致。
与 Player 控制图相比，共有 416 个像素变化。

独占内区包含 10,220 个像素。
控制组和深度写入组的结构相似度分别为 0.9493 和 0.9641。
峰差分别为 69 和 61 色阶，候选亮度误差为 3.94%。
原生服饰二、三交界的 41 个登记像素沿用既有色值。

## 随动回放

批次 `3781` 在 RTX 4060 上完成固定机位及两组 515 帧回放。
两组沿用 60 Hz 定步、960×540 画幅和 109 项输入。
角色状态、动画采样、镜头与关卡重开逐帧一致。
四帧产生画面差量，最大变化范围为 12 个像素。

两组进程卸载后的缓冲和图像计数均为零。
八项装配测试通过，覆盖材质槽绑定及暂时的目录访问冲突。
固定和随动输入分别记录原作与 Player 的证据。

## 原生走跑混合

实际角色动画图绑定待机、行走和跑步片段 9、7、8。
三个片段分别主导 267、129、119 帧。
权重和最大误差为 `4.01e-8`，走跑相位最大误差为 `1.12e-16`。
末帧待机权重为 1，角色接地停稳。

片段时长及原生动画输入见[原生移动动作](native-locomotion.md)。

## 收据

[结构化验收收据](evidence/2026-12-02/cloth03-production-depth.json)记录本轮各项结果。
运行目录为 `build/runs/20261202-164601-laevat-cloth03-production-depth-94e6ac/`。
生产工程入口为该目录内的 `project/playable.azureproject`。
`production-inputs.json` 记录单材质差异和输入摘要。
`fixed-result.json` 记录图像摘要、区域误差和机位结果。
`follow-result.json` 和 `animation-blend-result.json` 记录随动和走跑结果。
