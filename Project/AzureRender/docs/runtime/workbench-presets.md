# 工作台外观预览与草稿预设

> 文档类型：运行时模块
> 状态：生效
> 更新日期：2026-12-28
> 适用范围：编辑器中的预设、分层预览和草稿持久化
> 源码入口：[预设服务](../../src/editor/workbench/WorkbenchPresetService.cpp)
> 关联测试：[预设测试](../../tests/WorkbenchPresetServiceTests.cpp)、[滑块操作](../../examples/visual-novel/tests/check_workbench.py)

## 预览和保存

在编辑器的 `Draft Presets` 面板中选择管线、功能和读取路径。
拖动滑块可以调整描边、局部补光、阴影、曝光与天空。
`NPR Study` 中的 `Release Override` 仅解除读取路径覆盖。
若草稿已覆盖补光，两个面板中的 `Local Lighting` 均编辑该覆盖值。
一次连续拖动可整体撤销，关卡内容保持不变。
`Post Processing` 展开泛光、色调、白平衡、调色轮、LUT、暗角和色散。
`2D Layers` 调整[分层渲染](../architecture/layered-2d.md)的检查通道、实时灯光、天气和景深。
`Sequence Preview` 提供节点和节点内时间选择。`Level pose` 恢复关卡初始姿态。

[Story v2](visual-novel.md#story-document-v2) 按章节和片段排列节点。
定位时从预设重算轨道与角色差分，时长覆盖最后一个关键帧。
[Story Timeline](visual-novel.md#story-timeline) 与工作台共用游标和 `LayeredSequencePreview`。
在剧本面板编辑后，工作台按同一节点与时间更新视口。
鼠标按下期间只在内存构造文档并重新取样，释放后执行 `story.timeline.key`。
播放时由脚本处理选项和过渡。
停止时若剧本内容保持一致，工作台恢复原先的节点和时刻。

分层取样期间隐藏地面网格、三维操纵器、方位轴和导航提示。
工作台保留原有网格显示策略。
选择 `Level pose` 或旁路分层即可恢复三维工具。
播放分层界面时，输入聚焦提示显示在有足够空间的视口工具栏中。

每个打开的文档单独维护预览值。
切换标签时，其他文档保留各自的预览。

| 操作 | 作用 |
| --- | --- |
| `Save Draft` | 按名称保存当前可调字段的快照。 |
| `Update Draft` | 用当前快照替换同名草稿。 |
| `Apply Preset` | 将选中草稿作为当前文档的预览。 |
| `Delete Draft` | 从草稿库移除所选条目，当前预览保持原状。 |
| `Reload` | 从磁盘重新读取草稿库。 |
| `Reset to Level Defaults` | 清除工作台覆写，恢复关卡和其他预览来源的值。 |
| `Apply to Level` | 通过一次可撤销的事务将覆写字段写入关卡文档。 |

预览和草稿操作保持关卡文档的内容与脏标记。
`Apply to Level` 保留当前预览，供继续对照。
使用 `Save` 保存关卡后，文档内容才会写入关卡文件。
检查文档撤销后的画面时，可清除工作台覆写。

## 草稿文件

项目草稿库位于项目根目录的 `config/workbench-presets.json`。
独立场景使用场景文件旁的 `config/workbench-presets.json`。
同一项目中的文档共享草稿库。
重开项目时，编辑器按需列出草稿，按用户选择应用。
未绑定文件路径的文档可以调节预览，保存文档后可管理草稿。

`schemaVersion` 为整数 `1`。
`drafts` 数组最多包含 64 条记录，文件上限为 256 KiB。
名称按 UTF-8 计为 1 到 80 字节，区分大小写。
名称须唯一，首尾保留非空格字符，并排除控制字符和 `##`。

下例只覆盖三个字段。
面板保存时记录全部可调字段。
关卡采用默认管线时，草稿沿用目标关卡的管线选择。

```json
{
  "schemaVersion": 1,
  "drafts": [
    {
      "name": "Evening",
      "values": {
        "renderPath": 1,
        "exposure": -0.75,
        "skyIntensity": 1.25
      }
    }
  ]
}
```

| 字段 | 协议 |
| --- | --- |
| `pipelineId`、`featureIds` | 两者同时提供。管线和各功能均须已注册，功能列表内标识唯一。 |
| `renderPath` | 整数 0、1、2 对应独立通道、子通道、动态渲染局部读取。 |
| `antiAliasing` | 整数 0 至 4 对应关闭、边缘自适应、超采样、时域和多重采样。 |
| `outline` | 描边强度为 0 至 2。 |
| `shadowRadius` | 阴影滤波半径为 1 至 16 个纹素。 |
| `localLightStrength` | 局部补光强度为 0 至 2。0 关闭补光，1 为基准强度。 |
| `exposure` | 曝光补偿为 −8 至 8 EV。 |
| `bloomEnabled`、`bloomThreshold`、`bloomStrength` | 泛光开关、阈值 0 至 8、强度 0 至 2。 |
| `bloomSoftKnee`、`bloomScatter` | 软膝和散射均为 0 至 1。关卡省略散射时显示当前渲染器的默认值。 |
| `toneMapping`、`toneCurve` | 色调映射开关和曲线。曲线取 `aces` 或 `neutral`。 |
| `whiteBalance`、`lutContribution` | 色温与色调各为 −100 至 100。[查找表](color-grading-lut.md)权重为 0 至 1。 |
| `gradeLift`、`gradeGamma`、`tint` | 三组 RGB 分量各为 −1 至 1、0.2 至 4、0 至 2。 |
| `saturation`、`contrast` | 饱和度和对比度各为 0 至 2。 |
| `vignetteStrength`、`vignetteInner`、`vignetteOuter` | 强度 0 至 1，内径 0 至 2，外径 0.05 至 3。 |
| `lensDispersion` | 绿色与蓝色色散各为 −0.05 至 0.05。 |
| `lensRain`、`lensRipple` | 全屏雨滴和波纹折射强度，各为 0 至 1。 |
| `lensRadius` | 离焦模糊半径为 0 至 12 个像素。0 关闭全屏景深。 |
| `lensFocus`、`lensRange` | 三维焦平面距离和对焦范围，均为 0.01 至 100000 米。 |
| `lensWeatherFirst` | 布尔值。开启时先计算天气折射，再计算景深。 |
| `layeredView` | 0 至 6 对应合成、天气前、底色、法线、遮罩、深度和关闭图层。 |
| `layeredLight`、`layeredWeather`、`layeredBlur` | 打光、天气与景深强度倍率，各为 0 至 2。 |
| `skyMode` | 整数 0、1、2 对应程序天空、环境贴图和纯色。 |
| `skyColor` | 线性 RGB 数组包含三个分量，各分量为 0 至 1。 |
| `skyIntensity` | 天空亮度为 0 至 32。 |
| `skyRotation` | 天空朝向为 −360 至 360 度。 |

数值必须有限。空覆写、未知字段、重复键和未知版本会被拒绝。
设备缺少动态渲染局部读取能力时，对应选项禁用。
跨设备草稿仍可列出和删除，应用时检查设备能力与注册目录。

写入、撤销和重做共用文件锁，提交前核对原始字节。
锁文件位于 `config/.workbench-presets.lock`。
替换操作通过同目录的临时文件发布。
遇到外部改动时保留磁盘文件，并提示重新加载。
重新加载其他版本后，旧版本的文件操作受到保护。

## 编辑接口

界面和自动化均通过 `EditService` 调用以下操作。
修改操作供空闲编辑会话使用。
滑块以字段标识合并连续编辑。

| 命令 | 参数及结果 |
| --- | --- |
| `workbench.describe` | 返回当前值、覆写、设备支持、草稿名、存储状态、管线和功能目录。 |
| `workbench.preview` | 传入 `values` 合入字段，或用 `release` 指定要移除的单个覆盖字段名。管线与功能列表成对移除。 |
| `workbench.reset` | 清空当前文档的覆写并恢复最终输出。 |
| `workbench.post.view` | `view` 选择 `output`、`scene`、`bloom`、`tone` 或 `preLut`，仅用于会话检查。 |
| `workbench.sequence` | 返回节点、时长、当前位置、已触发的声源、转场配置与数据诊断。 |
| `workbench.sequence.seek` | 指定 `node` 与 `seconds`，空节点恢复关卡初始姿态。 |
| `workbench.draft.name` | 用 `name` 设置当前名称。 |
| `workbench.draft.save` | 指定 `name`，更新同名草稿时另传 `replace: true`。 |
| `workbench.draft.apply`、`workbench.draft.delete` | 按 `name` 应用或删除草稿。 |
| `workbench.draft.reload` | 读取并校验侧车文件，成功后发布新的目录。 |
| `workbench.apply-to-level` | 在文档事务的候选状态中校验并应用覆写。 |

[预设服务](../../src/editor/workbench/WorkbenchPresetService.hpp)归属 `AzureEditor`。
服务在编辑主线程解码字段，保留有类型的稀疏覆写。
宿主选择渲染器和分配目标前调用 `applyAllocation`。
其他视图来源处理完后，`previewFrame` 将覆写应用到帧副本。

[操作注册](../../src/editor/workbench/WorkbenchPresetOperations.cpp)区分会话检查点、文件检查点和文档事务。
[文件工具](../../src/editor/workbench/WorkbenchPresetFiles.hpp)与表情预设共享路径约束。
[原生回归](../../tests/WorkbenchPresetServiceTests.cpp)覆盖项目关卡和独立场景。
