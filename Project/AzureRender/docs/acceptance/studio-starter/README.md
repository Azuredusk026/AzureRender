# 夜航信标集成验收

2026 年 12 月 31 日在 Windows x64 Release 安装版通过验收。
设备为 NVIDIA GeForce RTX 4060 Laptop GPU，游戏分辨率为 1280 × 720。
[模板源码](../../../examples/studio-starter/README.md)共 28 个文件，227,455 字节。安装模板含 26 个文件。
[结构化记录](evidence.json)列出可执行文件摘要、进程、检查点和回归用例。

## 验收结果

| 环节 | 结果 |
| --- | --- |
| 项目中心 | 从 `studio-starter` 创建「夜航测试」。副本获得新标识，安装模板逐文件核对通过。 |
| 同一编辑器会话 | 改写开场和近岸选项，7 个节点全部可达。拖动状态栏，从 (64, 43.2) 移至 (100, 59.2)。 |
| 界面与动画 | 中英文各两种长度均无裁切。未编辑时保存 RML 字节不变。将眼部闪烁条件从 `phase > 0` 改为 `phase > 1`。 |
| 混音与历史 | 四路回环均有非零电平。BGM 增益从 0.25 调至约 0.577。连续撤销、重做各六次，再验证向场景应用预设的撤销和重做。 |
| 独立发布 | 重新打开副本并加载已保存的预设。在发布面板筛选公共示例，导出 `夜航测试.exe`。4 帧自检、预览及 1,258 个文件的摘要复核通过。 |
| 运行与恢复 | 从发布包启动两次 Player，共采集 19 个检查点。读档恢复一次短波，校准面板像素一致。场景修订号在各进程内保持不变。 |
| 结果分支 | 近岸信号 4 点亮岸灯，信号 5 返回杂音，远海信号 6 显示流星。身体切换 `Idle / Talk / React`。改过阈值的副本仅在成功时闪烁。 |

独立 Player 的读档画面输出到 `$output/return/restored.png`。
本次抓帧的 SHA-256 见 `evidence.json` 的 `player.restoredPngSha256`。
测试使用窗口输入回放和正式编辑命令。
未评估实体键鼠手感、扬声器听感和其他设备。

场景使用程序天空，日志中有默认环境回退警告。
游戏以场景音源的 `azure.audio-mix` 参数播放。预设通过混音面板应用到所选音源。

## 复验

在引擎根目录运行[专项脚本](../../../tests/python/test_studio_starter.py)。
`$install` 指向含该模板的安装根目录，`$output` 指向受管任务内的空目录。
以下完整流程命令交给 GPU 调度器执行。

冷启动较慢时，可依次运行三个阶段。
将 `--phase` 的值依次设为 `edit`、`publish`、`player`，沿用同一目录。

```powershell
python -B tests/python/test_studio_starter.py --install "$install" --output "$output" --phase all
```

本次全流程任务为 `17865`，运行约 101 秒。三段回执为 `edit.json`、`publish.json` 和 `player.json`。
任务 `17863` 的 20 项 Release CTest 及另行执行的 2 项源码检查均通过。
源码检查可用 `python -B -m unittest discover -s tests/python -p test_studio_starter.py` 复跑。

## 复测记录

首次项目中心测试在创建图形管线时超时。原入口复测通过，专项脚本为冷启动预留 100 秒。

首次公共资源比对多计了 55 个环境图库文件。
`game_public_assets.py` 的 `_world_selection` 对未引用的环境图库单独裁剪。
专项测试分别核对示例统计和实际保留文件，重新发布及复核通过。

## 通用组件编辑器拒绝动画图引用

独立对照任务 `17869` 在安装版副本中复现。模板使用 Animator Graph 的「场景控制器」编辑原图。
该路径的保存、发布和 Player 播放均通过。以下问题保留给引擎维护者。

1. 新建模板副本，选中 `pip`。在 Animator Graph 打开 `assets:/pip.azureanim`。
2. 用 `component.field` 将 `azure.animator` 的 `state` 从 `Idle` 设为 `Talk`。
3. 预期保留原图并接受已有状态。实测返回 `InvalidRequest / OperationFailed`。
   原文为 `Node pip: incompatible or missing asset asset = assets:/pip.azureanim`。
4. 把同一文件按原字节复制为 `assets:/pip.json`，将该组件的 `asset` 指向副本。
   再提交相同的 `state` 修改，操作成功。对照文件仅用于复现。

[动画图文档](../../../src/plugins/animator_graph/GraphDocument.cpp#L28)接受两种扩展名。
[组件字段](../../../src/ecs/GameComponents.hpp#L160)要求 `animation` 类型。
[通用资产表](../../../src/runtime/AssetTypeRegistry.hpp#L46)只登记 `.json`。
[字段更新](../../../src/editor/EditorProjectEditing.cpp#L318)触发[整组引用校验](../../../src/editor/EditorProjectEditing.cpp#L259)，因而拒绝原图。
