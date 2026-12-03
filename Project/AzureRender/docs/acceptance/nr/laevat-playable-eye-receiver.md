# 莱万汀可玩眼周接收表面

联合可玩工程为 `M_eyewhiteshadow_common_01` 设置眼部接收类别。
眼周网格和虹膜网格随角色的同一套蒙皮运动。
眼周网格有 36 个顶点及 96 个索引，虹膜网格有 210 个顶点及 948 个索引。
眼周和虹膜分别通过场景节点的 `materialSlots` 绑定材质。

## 生产入口

`$source` 指向受保护的联合可玩工程。
`$output` 指向独立生成目录。

```powershell
$materials = 'examples/endfield-atrium/production-materials'
$privateAssets = 'assets_private/laevat_skinned/production-assets'
$animationAssets = 'examples/endfield-atrium/production-animations'
python -B tools/endfield_native/prepare_atrium_controls.py $source $output --rear-floor --material-source $materials --asset-source $privateAssets --asset-source $animationAssets
```

持久眼周材质位于 `candidate:/linear-display-materials/material-7.azurematerial`。
角色节点按材质侧车的 UUID 解析现有槽位，材质文档通过纹理 UUID 读取项目内的线性纹理。

眼周乘色使用不透明附件中的眼部类别，覆盖倍率沿用可玩工程。
第 10401 帧的独立固定姿态装配见[眼部乘色接收表面](eye-multiply-receiver.md)。
本轮固定机位的 2560×1440 采集与留存图逐字节一致。

## 随动回放

在 RTX 4060 上使用 960×540 画幅、60 Hz 定步和 109 个操作。
各组均完成 515 帧，角色、动画、遮挡、镜头和关卡轨迹逐帧一致。
8 个关键帧覆盖待机、行走、背向及近景转镜。

眼部接收在 6 个样本保留了共 114 个乘色像素。
相对未限定接收类别的输入，共有 62 个覆盖像素被排除，保留的乘色色值一致。
两个背向样本整帧逐像素一致。
已分类的脸部、头发、衣料及皮肤像素在零覆盖对照中逐像素一致。

## 虹膜边缘

关闭边缘滤波的类别采集将 112 个乘色像素标为虹膜。
第 438 帧的 (413, 21) 与 (413, 22) 邻接虹膜，经前发透明层隔离仍保留原有显示色。
同姿态下将虹膜归入通用类，眼周启用与零覆盖对照在第 438、478 帧整帧一致，两点的 14 和 9 色阶差均为零。
诊断图使用独立的材质与显示配置，正式画面使用原有泛光、反射及抗锯齿设置。
动态原作画质继续按同姿态和同机位的参考对照。

## 缓存与收据

各回放共用一个受管可玩工程。
开跑前项目独占 5.30 MiB，共享 804 份经文件指纹与长度校验的资产缓存。
采集结束时整个运行目录独占约 64.4 MiB，其中项目独占缓存约 1.29 MiB。

16 项装配测试通过。
[结构化收据](evidence/2026-12-02/laevat-playable-eye-receiver.json)记录固定画面、逐帧对照、接收类别与实际独占字节。
运行目录为 `build/runs/20261202-232702-laevat-playable-eye-receiver-0e0fff/`，可玩入口为该目录的 `project/playable.azureproject`。

## 持久材质验收

公开材质夹具经同一装配入口安装含纹理引用的材质，播放器工程校验通过。
实际联合工程完成 24 帧烟测。第 20 帧与已验收画面逐字节一致，24 帧角色、镜头和动画记录一致，退出时缓冲和图像分配计数均为零。
联合工程的全资产扫描在 42 秒限额内超时，生产播放器完成启动与逐帧渲染。
[装配与回放收据](evidence/2026-12-03/laevat-eye-persistent-material.json)记录批次、缓存、输入与关键帧摘要。
