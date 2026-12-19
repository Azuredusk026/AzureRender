# AzureThesisDemo 答辩演示

在 Windows 10 或 11 x64 上保留整个目录，双击 `AzureThesisDemo.exe`。
界面使用中文字体。实时预览需要支持 Vulkan 1.3 的驱动，动态局部读取需要额外特性。
按 L 查看预录的固定帧，按 R 浏览已核验结果。两项功能均可离线使用。
`demo.mp4` 是三分钟无声操作示范，附中文字幕轨和同名 SRT。

## 操作

| 按键 | 功能 |
| --- | --- |
| F、空格、Home | 切换公开场景、播放或暂停、复位 |
| 逗号、句号、K | 前帧、后帧、下一个书签 |
| O、V | 切换内轮廓、轮看基础色至遮罩 |
| 1、2、3、D | 固定姿态切换路径、四图对照 |
| Z、单击画面 | 中心放大、指定位置同步放大或恢复 |
| R、T、G、P、N | 结果、批次、条件、对照、下个点 |
| 左右键、Esc、I、F11 | 切步骤、关闭、参数、全屏 |

## 三分钟主线

1. 前 30 秒播放 Fox 的 Run。按 Home 定格，按 O 和 K 观察重叠的腿。
2. 第 30 至 65 秒按 F 切到头盔。单击软管，交替按 O，再用 V 解释四邻域读取。
3. 第 65 至 110 秒检查 I 面板，用 1、2、3 和 D 验证同帧图像。指出差异像素数。
4. 第 110 至 155 秒按 R 看零差线，用 G 选 C 组，用 P 比较路径。T 显示独立的手机历史球体。
5. 最后 25 秒单击一点，沿着摘要打开 `results/raw/<SHA-256>.json`。核对原始时间与结论范围。

## 数据与边界

| 设备 | 场景 | 证据 |
| --- | --- | --- |
| RTX 4060 Laptop GPU，驱动 595.79 | Flight Helmet，1080p 与 1440p | 72 次主对照、32 次存储诊断、3 次参考 |
| Pixel 7，Mali-G710，Android 17 | 过程球体，历史归档 | 60 次正式运行，与头盔分开解释 |

桌面 1080p A 组第一区组传统路径均值为 0.324039968 ms。
子通道为 0.323969792 ms。相减得到 0.000070176 ms。
C 组两档相对传统路径的平均收益均未达到 0.01 ms 门槛。
数据仅覆盖所列设备与负载，硬件外部流量和手机头盔结果待验证。

在包目录用 PowerShell 执行 `./verify.ps1` 核对文件。
复算需要 Python 3.11。请在副本执行以下命令，保留原始交付摘要。

```powershell
python -B tools/study.py audit evidence/rtx-helmet-01
python -B evidence/2026-12-19-pixel7/verify.py
```

`arm64/` 内含 Android API 35 的程序、场景与 SPIR-V。
授权手机连接后，可运行 `python -B tools/mobile.py <序列号> arm64 <新输出目录>`。
现有球体记录不替代该项验证。

## 来源与许可

- Flight Helmet（`licenses/FlightHelmet.md`） 由 Gary Hsu 转换，采用 CC0。保留五个非透射网格，重采样基础色。
- Fox（`licenses/Fox.md`） 模型由 PixelMannen 制作，采用 CC0。绑定与动画来自 tomkranis，转换来自 @AsoboStudio、@scurest，采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)。Run 按 30 Hz 烘焙，补面法线并调整侧视机位。
- 两份场景清单位于 `scenes/`，包含上游版本、原始链接与摘要。回放保存各路径第零帧，共享相同内容的文件。
- Microsoft Visual C++ 14.44 x64 运行库来自 Visual Studio 2022 可再发行目录。Vulkan 驱动由系统提供。
