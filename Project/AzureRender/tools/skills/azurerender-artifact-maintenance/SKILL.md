---
name: azurerender-artifact-maintenance
description: 维护本机 AzureRender 开发产物，按天清理可重建内容、控制累计占用、处理冗余缓存与任务收尾。用于目录清理、空间不足及开发产物管理；日常只查轻量索引。
---

# AzureRender 目录维护

项目为 `D:/Projects/FYP/Project/AzureRender`。
先核对当前仓库及 `AGENT.md`。
项目产物、证据及必要恢复包均存放在项目目录。
本机技能调用版本管理中的项目工具。

## 日常入口

会话开始至多执行一次轻量查询：

```powershell
python D:/Projects/FYP/Project/AzureRender/tools/artifact_maintenance.py status
```

正常状态直接继续开发。
状态查询读取索引、卷余量及目录根标记。
构建、测试、采集及发布按实盘可用字节和预计新增量准入。
共享工作区实盘低于 100 GiB 时登记压力请求。
请求持续到实盘严格高于 150 GiB。
递归盘点只用于首次建立历史清单或明确的新范围。

每日维护入口为：

```powershell
python D:/Projects/FYP/Project/AzureRender/tools/artifact_maintenance.py daily --apply
```

普通任务完成后保留一天，必要诊断显式选三天或七天。
未关闭且无进程超过三天的活动目录自动回收。
`.keep` 标记默认十四天过期，长期保留进白名单。
未入库历史目录保留七天后由每日维护自动回收。
维护入口启动时自动核销失效外部租约与幽灵记录。
到期直接回收可重建的程序、中间件及缓存。
维护入口分批核验，连续回收全部符合条件的产物。
按目标核对活动进程、队列、交付直接目标与白名单。
交付与白名单不再向上递归锁定全部历史祖先。
普通解释器和历史 Markdown 路径不构成全局占用。
进程清单不完整时停止本批并记录原因。
单个任务核验失败时保留该目录，继续处理其他合格任务。
活动构建、测试及采集期间仅处理互不依赖的目录。

经用户授权的专项回收可以连续执行有界批次。
每批使用维护锁，核对活动引用并记录实际卷余量。
专项清单、临时文件及收据保存于 D 卷的维护目录。
历史工程缓存按资产标识、指纹、长度和完整摘要逐份核验。
现用工程缓存及登记的缓存证据按原地址保留。

项目技能发现入口为仓库的 `.agents/skills/`。
该目录与完整维护规则均保存在 D 卷。
本机每日十点的例行维护日程处于暂停状态。

开发管线缓存共享 `build/cache/vulkan/`。
程序名称及内容决定缓存代次，全部代次共享同一预算。
总池为 256 MiB、单文件至多 128 MiB、最多八项，闲置七天过期。
维护核对直接条目，并与运行时写入共用文件锁。

源码完整封存。普通精简证据保留三十天。
证据保存源码、结果、命令、日志摘录和必要截图。
正式长期结果按项目验收入口及版本管理保留。
只有明确的必要唯一输入才声明完整恢复包。
此类恢复包按实际容量写入项目目录，释放后保留七天。

## 空间压力调度

预算检查和运行监控按实际可用字节登记请求。
同卷工作树复用 Git 公共目录所属项目的维护索引。
压力登记状态独立于写入准入。

```powershell
python tools/artifact_maintenance.py pressure
python tools/artifact_maintenance.py pressure --apply
```

观察入口返回 JSON，并按本次实盘余量更新请求。
共享工作区低于 100 GiB 时派单，同一请求复用 `requestId`。
独立工作区使用 100 GiB 触发值。恰达触发值时保持原状态。
已触发的请求在 150 GiB 时仍然有效。
严格高于 150 GiB 时解除请求。

本机 Windows 计划任务 `AzureRender-VolumePressure` 在用户登录期间每五分钟运行一次。
任务调用 `pressure --apply`，仅处理已触发且可执行的请求。
候选耗尽时保留请求，待候选条件变化后重试。

调度器也可按 `active` 和 `actionable` 派给空间维护对话。
维护对话通过共享队列调用执行入口。
每个受管批次后复测；恢复后提前收尾。
活动进程退出或候选条件变化后，可接续原请求。
压力任务以常规受管批次核验到期产物，提交收据后复测实盘余量。有等待者时让出共享队列。`reason=queued-work` 表示收据中 `managed.queuedJob` 指定的调度进程退出后可接续同一请求。
候选耗尽时返回 `phase=waiting`，保留原因及收据。
每日例行入口继续按保留期维护。

## 创建与收尾

以下命令在引擎根目录执行：

```powershell
python tools/artifact_cleanup.py --new-run task-name --planned-bytes 33554432
python tools/artifact_cleanup.py --new-run task-name --planned-bytes 33554432 --input-run existing-run-name
python tools/artifact_cleanup.py --new-run capture-task --planned-bytes 1073741824 --retention-days 3
```

资产、受检程序、着色器及项目挂载沿用既有路径。
任务目录保存新增结果和源码差异。
主 Debug、Release 构建与当前安装目录持续复用。
独立工程副本需有具体专项用途。

持续写入的前台程序采用预算监控：

```powershell
python tools/artifact_maintenance.py run --run task-directory-name --timeout 600 --command program.exe arguments
```

调用方将输出参数指向任务目录。
监控每秒核对任务、卷余量及运行时限。
它提供采样保护，文件系统硬配额独立配置。
共享工作区及同卷工作树预计写入后 D 盘至少保留 80 GiB。普通写入边界通过 `artifact_budget.py` 追加预留。
GPU、CTest、性能采样及重测的完整命令通过 `D:/Projects/FYP-coordination/tools/dispatch.py` 串行执行。
Windows 调度进程异常退出后，原任务的下一次调度核对同目录的中断记录、原调度进程和受管子进程。
仅当旧记录明确为进程退出且两个进程均已消失时接续，保留原编号和本次接续收据。
进程标识重用、启动状态不明或历史记录缺失时保留占用，交总控单独核对。中断结果单列，验收取完整重测结果。
子进程的临时目录统一为任务目录下的 `tmp/`。
`TEMP`、`TMP`、`TMPDIR` 及 `SQLITE_TMPDIR` 均采用该位置。
运行器同时设置 .NET 主目录、解包目录及 NuGet 缓存。
这些专用目录位于任务的 `tmp/` 内。
临时文件计入任务配额，并按任务保留期回收。
使用独立缓存配置的工具须将其缓存参数指向任务目录。

Python 构建入口复用 `artifact_maintenance.managed_environment`。
调用时传入任务内的 `tmp/`，将结果作为子进程环境。
原型 Debug 可执行目标采用 `/INCREMENTAL:NO`。
主构建配置按项目调试契约持续复用。

```powershell
python tools/artifact_cleanup.py --finish build/runs/task-directory-name
python tools/artifact_maintenance.py resume --run task-directory-name
```

封存自动保存有上限的精简证据。
继续写入前先重开，活动输入引用在消费者封存后解除。
受管目录登记实际占用、输入引用及生命周期。
任务完成先写摘要再执行 `--finish`。
已验收且无需复用的中间目录使用 `--finish <目录> --release` 即时回收。
长期保留目录统一登记至 `build/maintenance/pinned-runs.json`。
交付入口直接目标与运行中进程保持只读。
清理单个任务时核对摘要、进程占用、白名单与索引。
正式定稿证据保存于 `docs/acceptance/`、`experiments/thesis/` 与 `FINAL_LAUNCH/`。
历史过程目录与未加白名单的抓帧按规则回收。
跨工作树排队使用既有安装、工程或回放数据时，调用方先按[跨工作树输入登记说明](../../../docs/development/artifact-retention.md#封存与重建)在输入所属索引取得租约。
登记成功后才能提交队列，租约覆盖排队和实际运行，最后一次使用结束后释放。
开发写入依据 D 卷可用空间与预计新增量。
生命周期代次用于保护并发重开及恢复。

## 历史缓存

每日入口读取 `build/maintenance/asset-copy-cleanup-policy.json`。
模型清单在声明的历史任务范围建立一次，日常复用清单。
与当前存活原件完整摘要一致的 `.glb` 副本按天回收。
当前输入锁中的全部文件、Git 跟踪文件及嵌套工作树受到保护。
源文件、输入锁及副本的身份在删除前再次核对。
逐文件来源保存在项目内的累计映射和批次记录。
同一文件标识的摘要在本次执行内复用，实际释放量按卷余量核对。

声明新历史范围时使用：

```powershell
python tools/artifact_asset_cleanup.py inventory --root build/runs/history-task --lock current-input-lock.json --catalog build/maintenance/model-copies.json
```

每日入口读取 `build/maintenance/cache-cleanup-policy.json`。
按缓存清单与当前输入锁核对冗余 `AZCACHE1` 载荷。
只有与仍保留原始资产完全一致的副本才回收。
当前工程缓存、Git 文件、嵌套工作树及链接保持保护。

复用目录清单及已知不匹配证明。
记录缓存头、原路径、存活源文件、摘要及实际释放量。
当前基准与正式原始采集按保留登记维护。
历史其他大目录处理时读取[历史目录](references/legacy-recovery.md)。

## 权限与验证

自动维护依据当前会话及持续有效的用户授权。
授权范围内的例行清理按核验结果执行。
自动审批审查拒绝的目标保持原状，保存阻断原因。
日常只汇报异常及必要的实际回收摘要。

Git 跟踪保护在批次起始时建立前缀索引。
批内删除复用同一索引，目标查询采用路径边界匹配。
索引包含符号链接的名称、目标及子模块目录。
维护工具的临时 Git 夹具位于项目维护测试区。
该测试区保存在 D 卷，并在测试结束时回收。

纯产物维护运行工具检查及主产物摘要核对。
编译、画面、GPU 和长跑按对应开发任务门槛安排。
普通生成产物按保留的源码与命令重建。
显式完整恢复包才使用 `restore --run`。
