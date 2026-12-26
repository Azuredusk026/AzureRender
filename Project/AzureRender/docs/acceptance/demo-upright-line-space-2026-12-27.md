# 演示正直 idle 与 RDC 白线空间验收

## 资源选择

本轮检查了 `D:/UE/UE Projects/UE_A2/UE_A2` 的角色和动作资源。
UE 工程包含 `SKM_Manny_Simple` 与 `MM_Idle`，文件为 `.uasset` 和 `.umap`。
该角色与 AzureRender 的 Laevat 场景不同，当前没有稳定的导入路径。

演示采用原作 RDC 包 `rdc-upright-line-space-2`。
该包使用 clip 0 和已捕获的白色对角线背景 shader。

## 隔离运行

演示副本由 `experiments/thesis/tools/npr_study/presentation_preview.py` 创建。
副本只修改 idle clip、演示背景和工作台语言设置。
正式 `projects/npr-study`、计时编辑器和论文性能基线保持不变。

最终运行目录为 `build/runs/20261227-011157-demo-upright-line-space-wb-en-e33874/`。
运行由 `D:/Projects/FYP-coordination/queues/wb-demo` 的 dispatch job 5 完成。

## 验收结果

- 状态为 `passed`。
- 动作 clip 为 0，录制 36 帧，截图文件为 36 个。
- 场景为 `assets:/01-portrait.azurelevel`。
- 工作台语言为英文，菜单与右侧控件可见。
- 背景为白色对角线线条空间，frame 19 已目视复核。
- `runtime.uiErrors` 为空，`nprStudy.active` 为真。
- `timingBaseline.sourceUnchanged` 为真。

最终 manifest 位于运行目录的 `presentation-preview/presentation-preview-manifest.json`。
旧队列阻塞和两次超时运行保留在同一任务系列中，作为失败记录。
