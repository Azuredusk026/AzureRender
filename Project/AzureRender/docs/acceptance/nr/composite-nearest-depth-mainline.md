# 角色乘色前置深度主干验收

日期为 2026-12-02。基线提交为 `86bbccd`。
材质画像使用 `composite.depthPrepass` 启用最近覆盖深度。
启用时选择眼部或脸部接收类别，深度由乘色通道管理。
完整声明见[角色材质画像](../../runtime/character-material-profile.md)。

## 材质与通用夹具

公开材质模式通过九个边界用例及莱万汀发影材质校验。
用例覆盖缺省值、接收类别、非布尔值和独立深度声明。
批次 `3766` 完成两个 Release 目标的构建。
`AzureRender.CharacterRepair` 通过，用时 34.53 秒。

批次 `3767` 完成最近深度夹具的 11 次 GPU 采集。
覆盖正反提交顺序、接收类别、零覆盖、多重采样和固定描述符。
各组最大线性误差为 0.002733，低于 0.008 门槛。
运行设备为 NVIDIA GeForce RTX 4060 Laptop GPU。

## 莱万汀固定机位

固定姿态工程逐项核对 223 份输入摘要。
Release Player 按 24 帧每秒采集两张 2560×1440 图像。
两帧的 RGB 像素均与留存 Player 基准一致。
脚本与表现层无错误，卸载后缓冲和图像计数均为零。

原作依据为[第 10401 帧实际重放](../../plans/2026-10-22-endfield-capture-handoff.md)。
与原作成片对照，三个发影观察点的峰差为 105、33、54 色阶。
固定基准回归通过，原作画质及动态发影保持待验。

## 收据

运行目录为 `build/runs/20261202-151945-laevat-composite-depth-schema-7a4ed4/`。
`fixed-receipt.json` 保存机位、帧差和程序摘要。
`nearest-depth/summary.json` 保存通用夹具的各组误差。
`build-final.log` 和 `schema-fixed-reference.log` 保存目标构建和校验结果。
