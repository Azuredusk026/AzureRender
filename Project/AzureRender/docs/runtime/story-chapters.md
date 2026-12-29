# 分章节视觉小说工程

Story Writing 支持完整的单表工程和按章组织的多文件工程。两种工程共用剧本编辑、图、时间轴、存档、字幕和语言切换。底层加载方式见[脚本分文件数据表](scripts-gameplay.md#分文件数据表)。

## 迁移现有工程

1. 打开已绑定的 Story Document v2。在 Story Writing 的写作页选择 `Split chapters`。
2. 编辑器用主文件名与章节 ID 生成同目录文件。例如 `story.azluadata` 的 `night` 章写入 `story.night.azluadata`。目标文件名已占用时保留原有文件并提示冲突。
3. 在工具栏查看章节文件数量。悬停可查挂载路径。单次撤销可恢复原始主表和清单，重做可重新生成相同的章节文件。
4. 在工程副本中运行 `Play current node` 或 `Play story`。当前节点预览冻结主表和全部章节，预览位置只写入内存。正常游玩按项目清单装配数据。

## 工程结构

`.azlualibs` 使用第二版。名称为 `story` 的表保留 `asset` 并声明有序的 `modules`。手工组织资产时可以使用章节子目录。

```json
{
  "name": "story",
  "asset": "assets:/story.azluadata",
  "modules": [
    "assets:/chapters/night.azluadata",
    "assets:/chapters/answering.azluadata"
  ]
}
```

每个文件均采用 `schemaVersion` 为 1 的数据表封装。主表的 `value` 保存剧本 ID、修订号、入口、公共预设、角色、变量、皮肤、界面和鉴赏等共享数据。每份章节文件的 `value` 只包含 `chapters` 与 `nodes`，其中 `chapters` 恰含一章。示意如下。

```json
{
  "schemaVersion": 1,
  "value": {
    "chapters": [{
      "id": "night",
      "title": "第一章",
      "scenes": [{"id":"booth","title":"值班室","nodes":["call"]}]
    }],
    "nodes": [{
      "id": "call", "speaker": "林澈", "text": "收到请回答。",
      "duration": 3, "preset": "evening", "next": "reply"
    }]
  }
}
```

同章场景引用的节点必须在该章文件中出现一次。剧本整体共享节点、章节和场景标识。跨章的 `next`、选项、热区和活动返回点按节点 ID 解析。模块顺序决定章节顺序，场景内的 `nodes` 决定大纲顺序。

单章上限为 4 MiB，全部章节合计上限为 32 MiB，剧本最多 256 章、4096 个节点。其他模块与章节共享库清单的模块预算。

分章译文与正文使用相同的表装配规则。
[导出与更新译文](visual-novel-player.md#导出与更新译文)介绍语言表的分配和挂载。

## 写入与重载

`story.source.split`、节点修改和历史回放通过同一套受限文件事务执行。编辑器先完整装配并校验候选内容，再在各目标旁写入暂存文件。未发生语义变化的表保留原始字节和文件时间。写入前复核主表、清单、全部章节及分层场景，发现外部修改时拒绝本次操作。

拆分先发布章节，再更新主表和清单。程序内发生错误时逐个回退已发布的文件。若回退期间出现新的外部编辑，编辑器保留冲突文件与旁边的恢复副本并报告路径。多文件写入分步完成，进程异常退出或断电时需核查清单和恢复副本。

`Auto reload` 对正文与分层场景进行两次一致性观察，清单变更由编辑线程重新解析挂载。章节解析失败时保留最近通过校验的画面，诊断包含出错章节。修正后可主动重载。

成功载入外部版本后，旧的剧本编辑历史失效。保存关卡不会重写章节正文。
