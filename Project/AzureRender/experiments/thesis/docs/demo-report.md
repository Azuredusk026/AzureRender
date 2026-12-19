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
