# 发布面板验收

## 验证范围

Windows x64，Release 安装树，独立的项目、编辑器设置与试玩存档目录。
[发布面板](../../../src/editor/panels/BuildPanel.cpp)通过编辑命令提交任务。
[后台任务](../../../src/editor/GameBuildJob.cpp)启动安装树内的 Python 和游戏原生入口。
文件清单、候选目录与提交规则见[发行事务](2026-12-28-publish-pipeline.md)。

## 操作路径

[回执检查](../../../tools/test_editor_publish_receipt.py)向实际控件发送输入。
选择发布选项后，依次记录设置、执行阶段和结果画面。
截图取自编辑器交换链。启动自检图取自候选游戏。
输入来自程序回放，未使用实体键鼠。

| 场景 | 输入 | 核对内容 |
| --- | --- | --- |
| 发布 | 剧情工程，中文目标，启用 ZIP 和启动自检 | 目录清单、原生入口、归档和末帧摘要 |
| 验证 | 在面板修改下一次的输出路径 | 已完成任务仍指向原目录 |
| 拒绝与恢复 | 场景检查器，改动临时成品中的脚本后还原 | 拦截异常、复核恢复、启动并关闭试玩窗口 |
| 失败与取消 | 探索关和场景检查器 | 日志归属、任务清理与继续编辑 |

[恢复检查](../../../tools/test_editor_publish_failure.py)使用独立的临时工程。
每个工程分别遇到一次 Python 缺失和一次构建工具缺失。
取消场景在安装版构建工具执行期间触发。
检查文档内容与历史记录后，新建空物体并撤销。

## 复现命令

每次使用新的受管输出目录。构建、图形回放和测试均通过调度器执行。
`$install` 指向完整安装树，`$project` 指向可独立复制的项目目录。

```powershell
$editor = "$install/bin/AzureRender.exe"
python -B tools/test_editor_publish_receipt.py `
  --executable $editor --install $install --output "$out/story" `
  --project $project --archive --test-launch
python -B tools/test_editor_publish_receipt.py `
  --executable $editor --install $install --output "$out/inspector" --play --tamper
python -B tools/test_editor_publish_failure.py `
  --executable $editor --install $install --output "$out/recovery"
```

## 构建与回归

调度 15173 在恢复 NativeAOT 前置依赖后超过时间预算。
后续调度先核对前置依赖，再按编译器记录选择变动的目标文件。
调度 15238 编译完本轮剩余目标，15246 完成 Release 链接并核对 32 个目标文件。

调度 15254 安装 2,978 项，含 2,268 个 CMake 安装文件和 710 个附带运行库文件。
调度 15263 逐一计算文件摘要，复核 40 个关键输入。
系统搜索路径仅含 System32 时，编辑器通过资源自检。
该检查与下表的 CTest 分别记录结果。

| 调度 | 内容 | 结果 |
| --- | --- | --- |
| 15233 | 图像预览、本地化、节点画布与子进程 | 4 项通过 |
| 15233 | 模块边界与检查样本 | 2 项通过，41 个目标、55,002 条包含关系，违规 0 条 |
| 15263 | 编辑事务、工程、编辑会话、剧本文档和剧本编辑 | 5 项通过 |
| 15263 | 新建项目与切换 | 1 项失败，测试创建的目录与既有失败用例重名 |

[缩略图](../../../src/ui/PreviewImage.cpp)在工作线程解码、缩小并转换颜色。
界面线程按回执摘要上传完成的图像。
[图像测试](../../../tests/PreviewImageTests.cpp)核对通道转换和过期请求。
[进程测试](../../../tests/ProcessRunnerTests.cpp)检查窗口关闭请求的归属。

## 构建窗口与命令注册

调度 15292 恢复托管编译依赖后超时，未进入工程回归。
调度 15322、15323 各保留了已完成的目标文件。
两次均未在时限内生成有效的 `EditorOperations.cpp.obj`。
[命令入口](../../../src/editor/commands/EditorOperations.cpp)负责装配，参数定义集中在[共用头文件](../../../src/editor/commands/EditorOperationGroups.hpp)。
[场景编辑](../../../src/editor/commands/SceneEditOperations.cpp)与[内容管理](../../../src/editor/commands/ContentEditOperations.cpp)分别注册原处理器。
调度 15329 更新构建图后超时，15332 完成后续构建图更新。
这两次均未执行 C++ 测试。

## 首次启动与重试条件

调度 15327、15333 均未在 45 秒内连接编辑器。
场景检查器首次创建材质管线组用时 51.35 秒。
这两次启动未执行面板断言。
`--workflow exploration` 和 `--workflow inspector` 可以分开运行两个场景。
`--pipeline-cache` 接受本机生成的 `.azpc` 文件。
该文件只复制到临时编辑工程的缓存目录，发行清单排除该目录。

## 回执与通知

调度 15337 在 64.2 秒内完成三个命令编译单元。
调度 15338 使用拆分前的安装版，记录 228 项命令描述。
场景检查器验证了两种缺失依赖，在校验工程阶段取消发布。
新建对象后撤销，文档摘要恢复。编辑器退出时缓冲和图像分配均归零。

回放中，发布面板已显示取消，状态栏还保留上一次缺失工具的错误。
[编辑会话](../../../src/editor/EditorSession.cpp)在启动下次任务和切换工程时清除上一轮的发布通知。
错误日志和其他操作的通知分别保留。
[事务回归](../../../tests/EditTransactionTests.cpp)同时核对两类通知的归属。

## 链接与事务验证

调度 15354 将 Release 受影响的待编译目标数降至 0。
调度 15355 通过正式预设链接编辑器、Player 和回归程序。
核对 36 个相关目标文件，以及运行入口和三项测试程序的摘要。

| 测试 | 耗时 | 结果 |
| --- | ---: | --- |
| `AzureEditor.EditTransaction` | 1.18 秒 | 发布互斥、失败回执、通知归属和工程切换通过 |
| `AzureEditor.ProjectFlow` | 3.06 秒 | 创建、独立标识、取消和保存后的历史通过 |
| `AzureEditor.StoryAuthoring` | 1.72 秒 | 剧本写入与多次保存前后的撤销和重做通过 |

本轮编辑器 SHA-256 前缀为 `581c573e8c473`，Player 为 `e25d66502c62e`。
