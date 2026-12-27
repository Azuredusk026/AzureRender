# A2 与 A3 RoomScene 实机验收记录

## 范围

本轮只验证渲染管线和五层动画链。
历史 GPU 矩阵与 `CapturePrefix` 改造已停止。
未提交的 14 个旧 GPU 脚本已恢复原状。
未跟踪的 `tools/gpu_project_prefix.py` 已删除。

本记录使用 A1 导出的真实 `RoomScene`。
来源为 `D:/Unity/Unity Project/Recovery/UnityProject/ExportedProject`。
导出报告包含 7392 个节点、88 个网格和 353 个动作片段。
导出目录保留三个烘焙时段项目和一个活动光照场景。

## 通用渲染方案

真实场景原先全部落入 `generic` 材质画像。
这会丢失脸部阴影、发丝各向异性和布料分段。
现用身份画像清单完成材质分类。
清单位于 `tools/importers/unity/profiles/roomscene_chiyin_materials.json`。

画像按 Unity 材质 GUID 匹配。
它不依赖角色名、路径或项目脚本。
导入结果包含 49 个 `skin`、2 个 `hair`、11 个 `fabric`。
其余 26 个材质保持 `generic`，供未识别资产安全回退。

场景日志确认保留 authored HDR 环境链。
运行时加载 1197 个辐照体样本。
导入报告包含 301 个 SH 探针和 50 个有效绑定。
光照场景还引用了 128 像素的天空反射探针。

## 两个独立场景截图

公开分层夹具的 Player 截图如下。

![公开夹具 Player 截图](../../build/runs/20261227-161042-story-b-evidence-311ce0/player/start.png)

A1 真实 `RoomScene` 的画像版截图如下。

![A1 RoomScene 画像版截图](../../build/runs/20261228-015347-core-release-visual-animation-91c5ae/roomscene-profiled-bloom/frames/frame_000000.png)

公开夹具的后期对照也已保留。

![公开夹具关闭 Bloom](../../build/runs/20261227-161042-story-b-evidence-311ce0/editor/no-bloom.png)

![公开夹具关闭 LUT](../../build/runs/20261227-161042-story-b-evidence-311ce0/editor/no-lut.png)

原始游戏截图包含 UI 和另一套服装状态。
因此它只用于差距定位，不能作为像素门禁。
画像版角色已恢复脸部色阶和发丝高光。
场景背景仍与原图存在色温和构图差异。

## A3 五层动画实机结果

角色控制器包含 Base Layer 与四个附加层。
附加层为 `LookPlayer`、`Facial`、`Talk` 和 `plankshake`。
真实资源包含 88 个渲染网格和 353 个动画片段。
一次实机捕获覆盖 12 帧和 0.9166667 秒 LookScale 时间。

`LookScale` 在零步长更新中改变头、颈和髋的姿态。
所有层权重稳定为 1、1、1、0.5。
形态权重跟踪已启用，脚本错误为零。
重绑定后报告仍为 88 个渲染器和 353 个片段。

轨迹报告位于：

`build/runs/20261228-015347-core-release-visual-animation-91c5ae/roomscene-profiled-a3-pose-trace/pose-report.json`

## 最小 Release 契约测试

dispatch 任务号为 `14368`。
任务运行目录为 `build/runs/20261228-015347-core-release-visual-animation-91c5ae`。
测试使用完整路径 `D:/Tools/VS2022BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/ctest.exe`。

| 测试 | 结果 |
| --- | --- |
| `AzureEngine.LayeredRigPresentation` | Passed |
| `AzureRender.NativeLightingPipelineGpu` | Passed |
| `AzureRender.ImportedMaterialStencilGpu` | Passed |

本轮没有提交历史 GPU 切片。
后续开发仍只运行直接受影响的少量 Release 契约测试。

最终封存任务为 `14406`。
它复用旧帧目录时被 Player 拒绝，目录必须为空。
任务仍完成受管目录封存，状态为 `closed`。
有效 Bloom 证据以任务 `14396` 的报告为准。

## 未闭合项与恢复条件

真实 `RoomScene` 的 ACES 参数已进入捕获清单。
项目级 Bloom 复核已在 RTX 4060 实机通过。
四级 Bloom 分配 3,552,768 字节，12 帧无运行错误。
任务为 `roomscene-profiled-bloom-r2`，dispatch 任务号为 `14396`。

源 Volume 只包含 LiftGammaGain 和未解析效果。
其 LUT 资产字段为空，无法证明真实 LUT 纹理已加载。
公开夹具的 Bloom 与 LUT 对照图保留在本记录中。

屏幕反射当前报告为 disabled。
天空反射探针已加载，偏心屏幕反射尚未完成实机证据。
源工程的五个 ReflectionProbe 都没有烘焙纹理。
导入报告因此记录五项 `unassigned-reflection-texture`。
因此 A2 完整渲染链仍标记为未闭合。

本记录只把 Bloom 和 ACES 标记为已验证。
LUT 纹理和偏心反射仍需要有效源资产。
当前 A2 完整链路仍因这两项保持未闭合。

目录暂不执行 `--release`。
释放会删除受管截图，而未闭合项仍需要复核。
