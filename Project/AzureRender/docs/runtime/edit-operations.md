# 编辑操作与文档事务

材质操作及参数见[材质制作](material-authoring.md)。
参数编辑经内容事务发布，槽位覆盖经场景事务修改。

> 文档类型：开发参考
> 状态：生产接口
> 更新日期：2026-12-29
> 适用范围：Windows 编辑器与自动工具

## 操作入口

`EditorSession` 持有文档与 `EditService`。
菜单、快捷键、面板与自动命令使用同一服务。
领域处理器注册到 `EditRegistry`。
`describe()` 返回操作标识、版本和参数模式。

编辑服务在宿主线程执行。
调用方在该线程维护候选、世界与历史。
异步工具在宿主线程提交已完成的提案。
会话关闭时先结束预览和构建，再释放文档。

新增操作通过 `add(EditDescriptor, Handler)` 注册。
处理器接收编辑上下文与参数，并返回 JSON。
描述声明文档写入、事务能力和空闲要求。
文档写入要求预览与构建均处于空闲状态。
`component.fields` 接收组件类型与字段对象。
相关字段在同一候选中校验，并建立一次撤销记录。
模拟使用 `preview.simulate` 和共同预览生命周期。
视口导航按模式策略在模拟期间保持可用。

| 操作组 | 操作标识 | 主要参数 |
| --- | --- | --- |
| 节点创建 | `node.create`、`node.child`、`node.add` | `id`、`parent` 或当前选择 |
| 资产放置 | `node.place`、`prefab.place` | `resource`，或 `asset` 与 `instance` |
| 节点属性 | `node.rename`、`node.visible` | `value` |
| 实例关系 | `node.prefab-source`、`node.instance` | `value` |
| 节点删除 | `node.remove`、`node.delete` | `index`，或当前选择 |
| 父级关系 | `node.reparent` | `id` 与 `parent` |
| 射线放置 | `asset.place` | `asset`、`origin` 与 `direction` |
| 内容目录 | `assets.catalog` | 可选 `type` |
| 文件制作 | `content.create-directory`、`asset.move/rename/duplicate/delete` | 来源、目标和影响计划 |
| 纹理配置 | `texture.describe/settings` | 资产集合和可选择字段 |
| 重导入与依赖 | `asset.reimport/dependencies` | 来源指纹、设置或方向 |
| 文件历史 | `content.undo/redo/discard` | 空参数或 `planId` |
| 组件恢复 | `component.remove`、`component.reset-field` | `type` 与可选 `field` |
| 任务与反馈 | `tasks.describe`、`feedback.describe/dismiss` | 空对象或错误 `id` |
| 路径服务 | `path.choose/history/remember` | 用途、路径与筛选 |
| 节点复制 | `node.duplicate` | 当前选择 |
| 变换 | `node.transform` | `translation`、`rotation`、`scale` |
| 选择 | `node.select`、`selection.click` | 身份或索引，以及 Ctrl、Shift 和可见排序 |
| 连续变换 | `viewport.gizmo-begin/update/commit/cancel` | 空间、枢轴与列主序世界矩阵 |
| 变换偏好 | `viewport.gizmo-options` | `space` 与 `pivot` |
| 组件 | `component.add`、`component.field` | `type`，或 `type`、`field`、`value` |
| 渲染 | `render.settings`、`render.preset` | `values` 或 `value` |
| 文档 | `document.save`、`document.reload` | 空对象 |
| 历史 | `history.undo`、`history.redo`、`history.end-edit` | 空对象 |
| 预览 | `preview.play`、`preview.pause`、`preview.resume` | 空对象 |
| 单步与停止 | `preview.step`、`preview.stop` | 空对象 |
| 预览切关 | `preview.level` | `value` |
| 工作区 | `workspace.reset`、`assets.reload`、`viewport.capture` | 空对象 |
| 视口状态 | `viewport.gizmo-mode`、`viewport.debug-overlay` | `value` 或 `enabled` |
| 项目 | `project.create` | 模板与目标路径 |
| 发布 | `project.build` | `install`、`output`，可选布尔值 `replace`、`archive`、`testLaunch` |
| 发行包 | `project.build.verify`、`project.build.play` | 空对象，读取当前项目的上次发布回执 |
| 任务控制 | `project.build.cancel`、`project.build.stop` | 空对象，分别请求取消当前阶段、关闭试玩窗口 |
| 导入 | `asset.import`、`asset.import-start` | `path` |
| 导入控制 | `asset.import-poll`、`asset.import-cancel` | 空对象 |
| 动画 | `animation.preview`、`animation.clear-preview` | 动画状态与采样参数，或空对象 |
| [变量观察](#脚本观察) | `script.watch`、`script.watch.pin`、`script.watch.clear` | 空对象 |
| 项目脚本 | `script.write` | `path`、`value` |

参数模式检查类型、必填字段与未知字段。
数值必须有限，数组与文本具有大小上限。
文件与纹理流程见[内容事务](content-transactions.md)。

发布前结束预览和导入任务，保存其他关卡。
发布操作保存当前关卡，生成[独立游戏包](game-publishing.md#发行事务)。
编辑器在任务期间锁定文档写入。
复核和试玩使用回执中的安装目录与目标，重新检查清单和归档摘要。

`editor.workspace` 查询中的 `build` 返回动作、阶段、取消状态和上次结果。
`output` 表示表单内容，`resultOutput` 与 `resultLog` 指向本次结果。
调用方在 `running` 结束后检查 `passed` 与 `cancelled`。
试玩中的 `stop` 只请求关闭当前试玩进程树的窗口。

`node.add` 使用空参数，并读取当前选择。
有选择时创建空子节点，无选择时创建空根节点。
创建完成后选择新节点，并形成一次撤销记录。
大纲 Add 按钮与自动工具调用同一操作。

组件属性继续使用运行时类型契约。
渲染、层级、引用与变换使用领域校验。

## 文档版本

`DocumentVersion` 包含三个字段。
`documentId` 标识当前文档实例。
`revision` 为单调递增修订号。
`contentHash` 为规范内容指纹。

比较同时检查实例、修订与内容指纹。
指纹采用 `fnv1a64:`，用于内容一致性检查。
授权范围由宿主按会话授权规则确定。
指纹的用途是发现内容变化。

保存、重开、文档撤销、文档重做与选择变化推进修订。
撤销文档改动后，即使恢复相同内容，旧请求仍会过期。
空选择具有明确的无目标状态。
节点、组件、资源和全部渲染字段参与指纹。

窗口布局、面板显隐、视口诊断与辅助显示使用窗口历史。
这些操作与文档操作按顺序撤销和重做，保持文档版本。
切换活动文档时释放前一标签的窗口历史。
连续窗口操作只合并或取消仍在栈顶的同一次操作。

## 请求与结果

`EditRequest` 包含请求与命令标识。
参数、基础版本与连续编辑合并键随请求提交。
调用 `execute()` 执行单项操作。
调用 `executeBatch()` 执行文档事务。

本机同步前端使用 `current()` 生成当前版本请求。
异步工具保留读取快照时的版本。
调用方按已授权的操作范围提交请求。
工具按注册描述发现扩展操作。

同步分派在操作开始时捕获规范文档快照。
该快照提供当前版本及差异基线。
操作后快照提供结果版本、差异及只读检查。
快照的复用范围限于单次宿主线程调用。

外部请求按完整基础版本校验过期状态。
只读操作写入文档时，服务拒绝并恢复状态。
失败恢复覆盖文档、历史和连续编辑状态。
目录查询等高频调用也遵守这些规则。

| 状态 | 含义 | 诊断码 |
| --- | --- | --- |
| Applied | 操作成功，结果包含新版本与差异 | 无错误码 |
| Rejected | 参数、启用条件或事务范围不符 | `RejectedOperation` |
| Stale | 基础版本与当前版本不符 | `StaleVersion` |
| Failed | 领域处理或候选校验失败 | `OperationFailed` |

结果中的 `diff` 使用 JSON Patch。
`value` 保存操作返回值。
`diagnostics` 保存诊断代码、消息或请求标识。
调用方根据状态决定展示、重新生成或修复。

## 事务与历史

批量操作上限为 128 项。
每项请求持有同一基础版本。
处理器依次修改候选上下文。
候选通过结构与引用校验后整体提交。

失败保持文档、选择、脏状态与历史。
成功批量形成一个撤销单元。
只读描述的处理器必须保持文档内容。
单项失败恢复文档状态与修订。

连续编辑共享合并键、选择与相邻修订。
同一次拖动形成一个历史单元。
松开控件、切换选择或执行会话操作结束合并。
撤销与重做恢复整次拖动结果。

文件、导入、构建与预览操作具有外部副作用。
这些操作以单项请求执行，并遵循领域恢复规则。
批量请求在执行前检查事务能力。
脚本写入仅接受项目挂载内的 Lua 文件。

脚本源码上限为 2 MiB。
构建期间脚本写入明确拒绝。
运行预览独立持有世界与脚本实例。
停止预览保持编辑文档状态。

### 剧本文件与历史

[剧本会话](../../src/plugins/narrative/authoring/StorySourceSession.cpp)随编辑文档创建和释放。
`SessionHistoryPolicy.scope` 标记一组依赖同一来源的会话命令。
`discardSessionHistory` 在内容替换时结束连续编辑，
从该服务的撤销栈和重做栈移除匹配项，保留其他编辑顺序。

| 操作 | 参数 | 结果 |
| --- | --- | --- |
| `story.describe` | 空对象 | 绑定状态、路径与最近通过校验的文档 |
| `story.source.status` | 空对象 | 检查与重载次数、版本序号、诊断和图形绑定复用次数 |
| `story.source.reload` | 空对象 | 立即核对两个文件和挂载引用，返回更新后的状态 |
| `story.source.watch` | 布尔值 `enabled` | 设置当前文档的自动检查开关 |
| `story.cast.plan` | 源角色 | [查看独立图层及差分需求](story-cast.md#图层映射) |
| `story.cast.instance` | 源角色、原定义、新标识、姓名与可选色调 | [同步新增精灵与角色](story-cast.md#新增独立图层) |
| `story.cast.copy` | 源角色、原定义、新标识、姓名和映射 | 复制角色并逐层改写表情 |
| `story.cast.stage` | 节点、原站位列表、角色和动作 | [上场、换角与移出](story-cast.md#节点站位) |
| `story.variable.references` | 可选名称和偏移量 | [查询变量读写位置](story-variables.md#查找引用) |
| `variable-set`、`variable-remove` | 名称、初值及校验参数 | [维护剧本声明](story-variables.md#编辑操作) |
| `story.node.assign` | 节点、原赋值表与新赋值表 | 一次修改节点进入时的整组赋值 |
| `story.choice.edit` | 节点、原稿位置、动作及[分支参数](story-choices.md#分支编辑操作) | 一步新增、替换、移动或删除选项 |
| `story.preview.play` | `node`，可选 `seconds` | 以独立数据表快照进入试玩，时间范围为 0 至 86400 秒 |

状态中的 `generation` 随成功发布的快照递增。
`checks` 统计来源检查，`reloads` 统计已加载来源的替换。
`discardedHistory` 累计已移除的作用域记录。
`bindingReuses` 在渲染器接收兼容的分层参数时递增。
具体恢复方法见[外部修改与试玩](visual-novel.md#外部修改与试玩)。

### 脚本观察

三项操作均使用空参数对象。编辑器从当前试玩会话读取数据。
`script.watch` 返回 `playing`、`enabled`、`paused`、`pinned`、`truncated`、`skipped` 和 `fields`。
编辑态返回空字段列表。启用方式和读取上限见[脚本变量观察](scripts-gameplay.md#脚本变量观察)。

字段使用 `node`、`asset`、`group`、`name` 四列定位。顶层字段的组名为空。
`type` 和 `value` 表示当前值，`referenceType` 和 `reference` 表示参考值。
类型采用 `boolean`、`integer`、`number` 或 `string`。缺失值记为 `null`，对应类型为空。
`change` 取 `current`、`equal`、`added`、`changed`、`removed` 或 `unavailable`。
整数与浮点数按不同类型比较。缺少的字段可能在读取时已被跳过，无法确定增删时显示 `unavailable`。

`script.watch.pin` 用当前实例的非空且未截断的取样建立或更新参考，拒绝超出容量的取样。
`script.watch.clear` 清除参考。这两项操作只影响临时观察状态。
`preview.pause`、`preview.step` 和 `preview.resume` 控制取样的游戏时钟。

## 选择与连续变换

`selection.click` 接收稳定身份和修饰键。
Shift 范围使用调用方提供的完整可见顺序。
当前对象为最近点击的范围端点。
选择服务维护锚点和大纲揭示请求。

`viewport.gizmo-begin` 保存起始文档与历史。
参数 `space` 使用 `world` 或 `local`。
参数 `pivot` 使用 `active` 或 `bounds`。
返回值包含枢轴矩阵和顶层选择数量。

`viewport.gizmo-update` 接收十六项列主序矩阵。
增量相对起始矩阵计算，经父级逆变换写入。
合法 TRS 分解遵守 `T * Rx * Ry * Rz * S`。
非有限、奇异及不可表示的剪切矩阵返回诊断。

`viewport.gizmo-commit` 结束单个撤销单元。
`viewport.gizmo-cancel` 恢复起始内容和完整历史。
取消同时恢复未保存标记与已有重做栈。
活动拖拽期间，其他制作与运行操作保持隔离。

ImGuizmo 负责绘制、命中和候选矩阵。
公共变换服务负责候选校验和文档写入。
源版本和许可见 `third_party/ImGuizmo/source.json`。
来源提交、适配说明与 MIT 许可随安装交付。

## 自动工具

帧回放的 `edit` 命令接收注册操作标识。
工具可执行注册扩展，无需增加命令分派。
示例使用当前本机版本提交同步请求。
异步提案直接使用 `EditRequest` 保留基础版本。

```json
[
  {
    "frame": 0,
    "command": "edit",
    "operation": "node.rename",
    "parameters": {"value": "检视对象"}
  }
]
```

## 验证入口

```powershell
ctest --test-dir build/ninja-msvc-debug `
  -R '^AzureEditor.(EditService|EditTransaction)$' --output-on-failure
```

契约用例验证各前端一致性和注册扩展。
事务用例验证失败恢复、合并与版本过期。
生产宿主与输入回放分别验证真实调用路径。
制作步骤见[编辑器教程](../tutorials/editor-first-game.md)。

内容引用、任务和放置见[内容制作服务](content-workflows.md)。

## 项目与工作区操作

目录快照、类型打开与对象预设见[内容导航](content-navigation.md)。
项目、模板与布局消费共同操作服务。
参数和生命周期见[项目工作区](project-workspace.md)。
项目激活重建文档服务，并保留用户设置。

## 批量属性与引用操作

字段、单轴重置与吸管见[属性编辑](property-editing.md)。
批量操作使用共同事务和撤销入口。
引用请求携带捕获文档版本。
