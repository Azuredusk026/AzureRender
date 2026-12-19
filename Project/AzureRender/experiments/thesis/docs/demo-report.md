# AzureThesisDemo 实施与验收

## P0 桌面画质

F01 基点为 `a609d5197`。Windows 使用 MSVC 14.44、Ninja、Vulkan SDK 1.4.350.0。
[构建日志](../evidence/demo/p0.log)与[二进制摘要](../evidence/demo/p0-build.json)记录 Release 构建。
首次配置误用引擎根目录，缺少 Assimp。改用独立工程后通过。
Pixel 7 归档副本执行 verify.py 返回 60 verified。

F02 由 ThesisRenderer 在调用线程持有设备、场景与命令。
每次提交后等待围栏。切换路径先构造候选帧，成功后替换，关闭时等待设备空闲。
预览和独立测量共用录制函数。球体默认 C 组，三路径[输出](../evidence/demo/sphere.json)与基点一致。

F03 在 RTX 4060 Laptop GPU 上通过 Windows 消息回放。
覆盖复位、描边、鼠标放大、路径、比较、最小化、恢复、缩放和退出。
受管任务中的 `window/outline.png` 与 `window/compare.png`记录实际窗口。实体键鼠待人工复核。

F04 的[场景清单](../evidence/demo/helmet-scene.json)记录五批共 93,986 个三角形。
下载中断导致的贴图摘要错误在补全文件后消失。
F05 使用 tests/visual.py，在 1920 × 1080 预热 3 帧，测量 12 帧。
A 和 C 各自的[三路比较](../evidence/demo/helmet.json)均为零差异，软管可见内轮廓。
[验证日志](../evidence/demo/validation.log)含 OBS 隐式层版本与重复注册告警，验证错误为零。
这些短测仅验收画面和调用。

## P1 头盔实验

F01 至 F05 的提交为 `9e11e32ac`。
F06 至 F11 的[构建日志](../evidence/demo/p1.log)对应独立 Release 工程。
[Android 部署](mobile.md)使用 NDK r27c 与 API 35。ELF 头已核对为 AArch64。
ADB 未列出设备。手机资格、三路头盔短测、正式运行及同场景跨设备对照待实机。

F06 的[预实验](../evidence/helmet-pilot/pilot.json)包含 20 份短测及 8 项存储差异。
A/B 与 C/D 在管线中分别只切换 N 和基础色的存储操作。
两组输出与命令计数均已核对。存储字段来自构造命令所用策略，未采集独立 API 跟踪。

F08 的[冻结计划](../evidence/rtx-helmet-01/plan.json)固定设备、驱动、文件摘要、顺序和门槛。
同一分辨率内交替执行 AC 和 CA，覆盖六种路径排列。
每个主区组含六个独立进程。诊断以正反顺序各配对一次。
正式运行每进程预热 300 帧，测量 1,000 帧，关闭验证、呈现和捕获。

F09 的[时间序列](../evidence/demo/drift.svg)记录九次预实验与三次正式参考负载。
参考为 1080p 传统 C 组。取九次均值的中位数作为中心。
稳定窗口要求九次极差低于中心的 10%。漂移上限取 5% 与三倍相对极差中较大者。
功耗与 GPU 时钟来自进程边界的 nvidia-smi。桌面需保持供电方式且温度不超过 82 °C。

按相邻不重叠的四对运行估计差值标准差 s。
最小差异 d 取 0.01 ms 和中心的 2.5% 中较大者。
轮数取 (2.8s/d)² 除以六后向上取整，至少一轮，超过五轮需复查预实验。
此规则用于选择探索性采样规模。超限区组保留并等待十秒，最多整组重试一次。

F10 的[索引](../evidence/rtx-helmet-01/index.json)包含 72 次主对照、32 次诊断和 3 次参考。
参考均值依次为 0.371563、0.371022 和 0.371075 ms，极差占中心的 0.146%。
无排除记录。两档 C 组相对传统路径的平均收益绝对值均低于 0.01 ms。
本次未取得经校准的外部流量计数，无法推断带宽收益。

[配对表](../evidence/rtx-helmet-01/pairs.json)用左侧均值减右侧均值。
正值表示右侧省时。每项以完整区组为单位重采样 2,000 次，报告百分位区间。
主条件每项仅六对，诊断仅两对。方差、P95 与 CPU 均值见 runs 字段。
原始 JSON 内的 pilot 状态表示单进程尚未审计，正式资格以整批复算为准。

F11 的结果页按 R 打开，T 切换批次，G 切换条件，P 切换对照，N 选点。
单击配对点可核对两次运行。选择历史球体时，缩略图为桌面参考示意。
头盔 1080p A 组第一区组 001-0-2 减 001-0-1 得 0.000070176 ms。
Pixel 7 历史球体首个高复杂度 1440p 区组对应差值为 −0.700995424 ms。

## 复测与复算

在 thesis 目录使用独立的新目录。下列命令要求 PATH 中有 nvidia-smi。
中断后原目录执行 collect，保留已登记尝试。audit 校验计划、封存摘要与各运行。

```powershell
python -B tools/study.py pilot "$r/pilot" --build $b
python -B tools/study.py freeze "$r/study" --pilot "$r/pilot"
python -B tools/study.py collect "$r/study" --build $b
python -B tools/study.py audit "$r/study"
python -B tools/drift.py "$r/pilot" "$r/study" "$r/drift.svg"
python -B tests/visual.py $b "$r/sphere"
Copy-Item -Recurse "$r/sphere/C-drlr" "$r/sphere-drlr"
python -B tools/results.py --out "$b/results" --temp "$r/tmp" --previews $r --pixel7 --study "$r/study"
```

复算已归档批次时，将 audit 的参数换成 evidence/rtx-helmet-01。
结果生成还使用 README 中的头盔画面。导出工具在临时副本核验历史归档。

## P2 角色与交付

F06 至 F11 的提交为 `3f3720774`。
F12 至 F15 的提交可用 `git log -1 --grep="feat(P2): 交付公开角色"` 定位。
[最终构建](../evidence/demo/p2.log)使用与 P1 相同的基准程序和着色器。
[公开包清单](../evidence/demo/delivery.json)记录可执行文件、数据与录像摘要。

F12 的 [Fox 场景](../evidence/demo/fox-scene.json)采用 30 Hz 固定时间步。
[四帧双次复验](../evidence/demo/fox.json)覆盖 0、8、16 和 26 帧。
两次 A 和 C 各组三路零差异。原模型缺少法线，逐帧面法线使棱线参与描边。
侧视时双耳部分重合，建议聚焦前后腿与尾部。动态样例仅用于画质验证。

F13 的[本机角色](private-scene.md)使用七个批次和 60,513 个三角形。
在窗口中切换了头肩近景、描边和比较。第零帧三路零差异，几何外壳全程关闭。
简化着色用于本机 QA。私有场景及捕获均未入库或打包。

F14 的[离线捕获](../evidence/demo/captures.json)来自 36 次独立 Vulkan 绘制。
每项对应公开场景、第零帧和预览通道。数据按 RGBA 摘要去重。
回放模式复用 C 组的诊断通道。程序在进入结果页时验证表、缩略图和原始文件。
设备缺失、切换失败、无数据和摘要不符分别显示状态。

F15 的[答辩脚本](../delivery/demo.md)与录像覆盖五个步骤。
录像使用实际窗口动画与按键操作，定格停留按讲解时长编排。
视频为 H.264、1440 × 900、15 fps、2,700 帧，时长 180 秒。
内嵌中文可选字幕，另附 SRT，无录音。未安排独立答辩者实操。

### 发布与验证

本机发布目录为引擎根目录下的 `dist/AzureThesisDemo`。
在新的受管任务内按 README、[复算](#复测与复算)和[移动端](mobile.md)准备输入。
ARM64 输出目录使用 `$r/arm64`。构建参数 `$crt` 指向 Microsoft.VC143.CRT 的 x64 可再发行目录。
录制需要 Pillow 13 与 imageio-ffmpeg 0.8.2，运行程序无需 Python。

```powershell
foreach ($k in 0,8,16,26) {
    python -B tests/visual.py $b "$r/fox$k" --scene fox --pose $k
    python -B tests/visual.py $b "$r/repeat$k" --scene fox --pose $k
}
python -B tools/rehearse.py capture "$b/AzureThesisDemo.exe" "$r/film"
python -B tools/rehearse.py encode "$r/film" "$r/demo.mp4"
python -B tools/deliver.py $r $crt "$r/package"
& "$r/package/verify.ps1"
python -B tests/offline.py "$r/package" "$r/offline"
```

打包按已核验的公开模型摘要筛选输入。build.json 单列当前文件与测量构建的差异。
本次桌面测量输入摘要全部匹配。移动目录后 457 个文件通过核验。
副本内复算得到 88 个桌面配对点和 60 次历史手机运行。
[自动回归](../evidence/demo/full.log)包含原始负载、场景转换、资格、完整性与重试检查。

首次离线恢复测试用 N 切至下一点，却按原点比较截图。
改用 R 重新打开结果页后，[同一选点复验](../evidence/demo/offline-fixed.log)通过。
测试副本移除了源场景、着色器、复算工具和设备证据目录，并指定不存在的 Vulkan 驱动。
实际另一台断网电脑、实体鼠键及未参与开发者的讲解复核仍待现场安排。

录制依赖下载中断，哈希校验拒绝不完整文件。
编码使用本机已安装且与安装清单摘要一致的 FFmpeg。
离线包只提供成片和字幕。硬件外部读写量及同负载手机对照仍待采集。
