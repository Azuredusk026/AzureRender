# Unity 多场景与主数据验收记录

## 固定包内容

固定目录为

`D:/Projects/FYP/Project/AzureRender/build/runs/20261227-225503-a1-uv-hull-project-6ef6bb`

`unity_project.py` 根据 Build Settings 顺序生成五个场景索引。

| buildIndex | 场景 | 独立项目 |
| ---: | --- | --- |
| 0 | Boot | `multiscene/Boot/project.azureproject` |
| 1 | AssetLoad | `multiscene/AssetLoad/project.azureproject` |
| 2 | Entry | `multiscene/Entry/project.azureproject` |
| 3 | RoomScene | `project/project.azureproject` |
| 4 | Transition | `multiscene/Transition/project.azureproject` |

主数据表位于 `multiscene/data/project-data.azluadata`，大小为 3,695,134 字节。表中包含 1,554 个音频条目和 20 个 `MasterData` ScriptableObject 条目。音频条目保留 GUID、来源路径、扩展名、字节数和通用角色。主数据条目保留来源 GUID、对象类型、字段值和源 SHA-256。

工程索引位于 `multiscene/data/project-data-manifest.json`，场景索引位于 `multiscene/multiscene-index.json`。
数据表同时包含四条按 Build Settings 顺序生成的 `next` 转场边，启动场景为 `Boot`。

## 调度证据

| 任务 | dispatch 号 | 结果 |
| --- | ---: | --- |
| 工程级场景、音频与主数据提取 | 14451 | 5 场景、1,554 音频、20 主数据 |
| 转场边刷新 | 14456 | 4 条连续 `next` 转场边，启动场景为 Boot |
| 五场景编译 | 14452 | Boot、AssetLoad、Entry、RoomScene、Transition 均有项目入口 |
| 五场景 Player smoke | 14454 | 每个场景 3 帧，5 个入口均返回 0 |

五场景 Player 证据保存在 `multiscene/evidence/summary.json`。五个入口的 `scriptErrors` 和 `presentationErrors` 均为 0，实际加载场景名与入口一致。

## 运行时开放项

本记录确认导出器已生成通用场景索引和主数据表。音频播放、场景切换时机和主数据驱动的玩法逻辑仍需原生运行时挂载，需求已登记在 [`A1-ENGINE-NEEDS.json`](A1-ENGINE-NEEDS.json)。
