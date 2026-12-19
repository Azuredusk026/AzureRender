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
