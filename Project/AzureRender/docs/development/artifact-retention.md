# 产物管理

## 着色器验证预约

混合编译验证预约 64 MiB 产物空间。
完整程序目录按构建程序总量及 64 MiB 余量预约。
目录验证编译全部条目，并逐份比较当前构建程序。
全部通过后保存副本摘要，仅回收与原文件一致的二进制副本。
写入依据目录边界、D 卷可用空间和预计新增量。

## 执行清理

项目产物与恢复包均存放在项目目录。
本机使用[目录维护技能](../../tools/skills/azurerender-artifact-maintenance/SKILL.md)。
仓库发现入口为[项目技能](../../../../.agents/skills/azurerender-artifact-maintenance/SKILL.md)。
技能、规则、脚本及项目产物均保存在 D 卷。
日常会话至多执行一次轻量索引查询。
历史大目录采用缓存清单和每日有界清理。
资产数据库的[源文件快照](asset-source-cache.md)采用有界无损压缩。
暖缓存复用验证结果，单链接旧大缓存随资产刷新迁移。

```powershell
python tools/artifact_maintenance.py status
python tools/artifact_maintenance.py daily --apply
```

正常状态直接继续开发，清理记录写入 `build/maintenance/`。
按受管目录核对进程参数、持有者、排队任务与白名单。
仅延后相关目录，进程清单不完整时停止本批。
保护 `FINAL_LAUNCH/` 启动目标直接目录、活跃进程及白名单。
长期保留统一登记至 `build/maintenance/pinned-runs.json`。
维护启动时运行 `reconcile_index`，核销失效外部租约与缺失目录记录。
无进程的活动目录连续三天无写入后，可按陈旧任务回收。
排队任务继续保护其输入链。显式要求恢复包的任务先完成封存。
回收前复核子目录中的最近写入时间和活动进程。
`.keep` 标记默认十四天过期，到期后不再阻止回收。
未加 `retainRecovery` 且过期的封存漂移目录自动回收。
未入库历史目录保留七天后由每日维护自动清理。
禁止在 `build/runs/` 下新建整套 CMake 构建目录。
主 Debug 构建对 MSVC 目标启用 `/INCREMENTAL:NO`。

正式定稿证据保存于 `docs/acceptance/`、`experiments/thesis/` 与 `FINAL_LAUNCH/`。
`build/runs/` 中的历史过程目录与未加白名单的抓帧按期回收。
专项调用 `artifact_maintenance.maintain` 时仍支持显式 `capture_copies` 核验。

清单须覆盖全部抓帧，副本位于独立子目录并保留原路径层级。工具核对单链接、封存摘要、构建树外原件和 Git 提交内容，逐项记录来源、SHA-256 与 Git 对象。缺少原件、存在差异或仍有租约时保留任务。原件始终只读。
Markdown 中的历史路径用于定位证据。需要持续使用的输入通过 `--input-run` 或交付锁登记。
进程审计按队列登记的 PID 和调度命令识别等待者。
维护入口按封存时登记的占用量从大到小分批核验。
每批复核活动进程，连续回收符合条件的产物。
传入显式时限时，删除前再次检查剩余时间。
收据记录受保护项、完成情况及停止原因。

每个受管批次使用独立的 `batchId`。
回收前用短事务登记 `releasing` 和 `releaseBatch`，保留原预约。
递归删除在事务外执行，其他任务可以同时登记或退出。
删除期间禁止重开目标、重建同名任务或新增直接和间接输入引用。
确认目标消失后用第二个短事务写入 `released`、回收收据并归还预约。
删除失败登记 `blocked-release`。中断遗留的 `releasing` 和失败任务均保留封存摘要及预约，按批次核对残留后再处置。
逐项结果随生命周期更新写入索引的 `maintenance_receipts` 表。
最新批次同时输出 `managed-maintenance-latest.json`。
索引收据保留三十天，重试建立独立批次。
目录逻辑大小使用 `logicalBytes`，卷实测差值使用 `volumeFreedBytes`。
卷采样失败时，收据保留空值和采样错误。
日常回收遇到 Git 暂存索引变化时结束当前批次，并记录 `git-state-changed`。
显式指定目录的回收在索引变化时重新读取全仓跟踪路径、链接目标与子模块范围。
全部候选均未受保护且复读时索引稳定，才继续回收并在收据的 `indexRechecks` 中记录前后摘要。
新增跟踪范围与候选重叠或复读期间索引再变时，当前批次停止。
下次回收按当前 Git、活动引用和封存摘要复核剩余项。

经用户授权的专项回收按空间目标连续执行有界批次。
每批使用维护锁，核对活动引用并记录卷余量。
专项清单、临时文件及收据存放于 D 卷的维护目录。
缓存核验可使用历史工程挂载的存活源文件。
源资产标识、缓存指纹、载荷长度和完整摘要须匹配。
保留现用工程缓存和明确登记的缓存证据。

前台空间监控每轮遍历活动任务一次，预算检查复用该结果。
根目录及链接保护在接受统计前完成核验。
监控实现及局部开销见[专项记录](../acceptance/recovery/storage-monitor-cost.md)。
纯产物维护执行工具检查及源文件、主产物摘要核对。
编译、画面、GPU 测量和长跑按所属开发任务安排。

Git 跟踪集合在批次开始时建立不可变前缀索引。
每个目标按完整路径或目录边界查询保护状态。
索引覆盖符号链接目标与子模块目录。
测试用临时 Git 仓库位于 D 盘维护测试区，结束后回收。

## 保留与预算

| 内容 | 规则 |
| --- | --- |
| 普通生成任务 | 完成后保留一天 |
| 必要短期诊断 | 显式选择三天或七天 |
| 陈旧未关闭活动任务 | 无进程超过三天自动回收 |
| `.keep` 保留标记 | 默认十四天过期，长期保留进白名单 |
| 未入库历史任务目录 | 保留七天后自动回收 |
| 当前基准与唯一输入 | 登记至 `build/maintenance/pinned-runs.json` |
| 精简证据 | 源码完整保留，附加日志及截图按需摘录，保留三十天 |
| 显式完整恢复包 | 按实际容量创建，释放后保留七天 |
| 开发产物 | 按 D 卷余量及预计新增量判定写入 |
| 外部程序日志 | 每份至多 16 MiB |
| Vulkan 管线缓存 | 单文件 128 MiB、总池 256 MiB、最多八项，闲置七天过期 |
| 历史模型副本 | 与存活原件完整摘要一致后回收 |

普通生成任务在保留期后直接回收。
精简证据包含源码、结果、命令、日志摘录和必要截图。
编译程序、中间件及可再生成缓存按生成产物处理。
完整恢复包用于显式指定的必要唯一输入。

正式验收证据和历史原始采集按各自保留登记维护。
正式长期结果进入版本管理及所属证据入口。
临时目录的保留标记说明实际用途及复核条件。
普通任务通过活动引用保持输入可用。

## 空间门禁

```powershell
python tools/artifact_cleanup.py --new-run task-name --planned-bytes 33554432
python tools/artifact_cleanup.py --new-run task-name --planned-bytes 33554432 --input-run existing-run-name
python tools/artifact_cleanup.py --new-run capture-task --planned-bytes 1073741824 --retention-days 3
```

任务名使用小写英文与连字符。
返回路径采用日期、任务名和随机短码。
资产、程序、着色器及项目挂载引用已有路径。
独立构建及整套工程复制需有专项用途。

追加写入前检查预计新增量与卷余量：

```powershell
python tools/artifact_budget.py --run build/runs/task-directory-name --planned-bytes 1048576
```

共享工作区和同卷工作树预计写入后 D 盘至少保留 80 GiB。
预留额度、按文件标识去重的实际分配和卷余量分列统计。
共享工作区实盘低于 100 GiB 时登记压力请求。
请求持续到实盘严格高于 150 GiB。
单个任务核验失败时保留该目录。同一轮维护只记录一次阻塞，后续批次继续核验其他任务。
下一轮重新检查保护状态和目录内容。嵌套 Git 工作树保持原状。
目录链接及联接按路径门禁拒绝。

GPU、CTest、性能采样和重测均经共享队列串行执行。包装脚本按实际工作选择类型。
队列外旧测试退出前仅允许独立纯 CPU 构建利用空窗。纯编译包装脚本使用 `--kind build --cpu-only`，混有设备测试的脚本走普通队列。
共享调度为子进程设置 `AZURE_DISPATCH_SERIAL=1` 和 `CTEST_PARALLEL_LEVEL=1`，采集器按输入顺序逐项执行。脚本调用 CTest 时使用 `-j 1`。正式计时在独占条件下重测。

```powershell
python D:/Projects/FYP-coordination/tools/dispatch.py run --owner $owner --task $task --run $name --kind gpu --estimate 90 --timeout 140 --command $program @arguments
```

其他轻量前台命令使用预算监控。

```powershell
python tools/artifact_maintenance.py run --run task-directory-name --timeout 600 --command program.exe arguments
```

程序输出参数须指向该任务目录。
子进程临时文件统一放入该任务的 `tmp/`。
运行器设置 `TEMP`、`TMP`、`TMPDIR` 及 `SQLITE_TMPDIR`。
它同时将 .NET 主目录、解包目录及 NuGet 缓存设于任务内。
自定义 Python 入口复用 `artifact_maintenance.managed_environment`。
临时文件按实际占用登记，到期由维护对话回收。
独立缓存配置通过工具参数指定到任务目录。
监控每秒核对占用、卷余量及运行时限。
监控按采样时仍存在的文件统计规模。
任务根目录、链接及权限异常按失败处理。
超限只停止本次启动的子进程树，结果保持可检查。
Windows 使用作业对象管理前台命令及其派生进程，超限时回收整棵进程树后释放任务占用。
调度期间，索引登记任务编号、调度进程和受管进程。异常退出后，同目录的下一项任务取得独占令牌时，核对旧编号、输出路径和中断记录。
仅当调度器确认旧队列进程退出且两个进程均已消失时，才在同一索引事务内接替占用。
接续信息保存在任务索引的 `lastInterrupted` 和新进程收据的 `previousInterrupted`。中断项保留原状态，完整重测单独验收。
进程仍在、标识已重用、仅有启动占位或调度历史缺失时，由总控核对进程与原始凭据。
卷余量在采样间隔内可能发生变化。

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
压力任务完成受管批次并复测实盘余量后检查共享队列。有等待者时，维护提交本批收据并让出队列。`managed.queuedJob` 记录接续批次，`reason=queued-work` 的请求在该批次退出后恢复调度。
候选耗尽时返回 `phase=waiting`，保留原因及收据。
每日例行入口继续按保留期维护。

## 封存与重建

```powershell
python tools/artifact_cleanup.py --finish build/runs/task-directory-name
python tools/artifact_maintenance.py resume --run task-directory-name
```

最后一项写入为验收摘要。成功和失败均在结束时执行 `--finish`，保留源码、清单、验证记录和日志摘要。
共享调度器 `dispatch.py run` 的最后一批可在 `--command` 前指定 `--finish`。命令退出并归还运行令牌后封存目录，返回 `closeout` 状态和证据摘要。尚有分批输出或待补写验收记录时，先完成全部写入，再用独立封存命令。
已确认可再生成的末批可同时指定 `--finish --release`，仅在命令成功且保护检查通过后回收。执行失败保留诊断，等待超时且未启动的任务仍可接续。
共享工作区的 CTest 使用单路 `-j 1`。纯编译包装脚本可声明 `--kind build --cpu-only`，脚本内只执行编译和链接。包含设备、测试或计时的任务按原类型提交，等待同机套件退出。
已经验收的可重建中间目录使用以下命令，封存通过后立即核验并回收。

```powershell
python tools/artifact_cleanup.py --finish build/runs/task-directory-name --release
```

回收范围限这一项。已有封存发生变化时保留原记录，核对新增文件后单独处理。
保护范围限 `FINAL_LAUNCH/` 直接启动目录、交付锁直接目标、活跃进程与白名单。
交付与白名单不再向上递归锁定全部历史上游祖先。
长期保留统一登记至 `build/maintenance/pinned-runs.json`，可选 `expiresAt` 字段。
Markdown 里的历史路径仅用于追溯。
交付目录和同一项目的开发安装各复用一处。审阅不同配置时优先共享只读资源。
房间收口期间复用 `room-tier-publication` 安装，受管索引在已有 12 个未回收的 `room-tier-*` 时拒绝新增。
继续写入先执行 `resume`。
同一工作树的活动输入在创建消费者任务时通过 `--input-run` 登记，消费者封存后解除。
跨工作树使用其他任务中的 Release 安装、工程或回放数据时，先在输入所属工作树登记租约，再提交共享队列。
输入名取自该工作树的 `build/runs/` 直接子目录。登记范围包括由脚本间接启动的播放器及其资源。
消费者保存返回的令牌，跨批次复用时持续持有，最后一个使用者退出后由登记人释放。

```powershell
$lease = python tools/shared_resources.py inputs --build $producerBuild --consumer $consumerRun --owner $owner --input-run $inputRun
if ($LASTEXITCODE -ne 0) { throw '输入租约登记失败' }
$token = ($lease | ConvertFrom-Json).token
# 保存令牌，按项目入口提交并等待使用这些输入的队列任务。
python tools/shared_resources.py release-inputs --build $producerBuild --owner $owner --token $token
```

生命周期代次保护重开、封存、回收和恢复的并发状态。
前台监控在登记预留足以覆盖用量时只读索引。实际用量需要追加预留时在写事务内复核。索引短暂占用期间，监控继续核对实盘余量、子进程状态和运行时限。

普通产物按证据中的源码和命令重建。
必要完整恢复包在创建时显式声明 `--retain-recovery`。
该类任务才提供 `artifact_maintenance.py restore --run`。
恢复中断的目录继续计入预算并受保护。

## 旧任务缓存

历史模型清单在声明范围建立一次：

```powershell
python tools/artifact_asset_cleanup.py inventory --root build/runs/history-task --lock current-input-lock.json --catalog build/maintenance/model-copies.json
```

`asset-copy-cleanup-policy.json` 在每日入口装配该清单。
工具只回收同名同大小且完整摘要与存活原件一致的 `.glb` 副本。
当前输入锁中的全部文件、Git 跟踪文件、嵌套工作树及链接受到保护。
存活原件、输入锁和副本的身份在删除前再次核对。
删除前持久化记录完整路径和来源摘要。
来源映射保存在 `build/maintenance/`，按回收路径记录原件及摘要。

同一文件标识的内容摘要在本次执行内复用。
版本管理保护从 Git 索引读取路径，索引链接同时保护其名称和实际目标。
普通任务按共享路径读取模型。

开发构建共享 `build/cache/vulkan/`，按设备、驱动与缓存标识复用管线数据。
程序名称及内容共同决定缓存代次，所有代次共享容量上限。
写入持有文件锁并采用同目录原子替换，磁盘峰值至多为 384 MiB。
维护入口检查目录直接条目，筛选受管缓存。
缓存清理与写入共用文件锁，Git 跟踪文件及链接保持保护。
维护记录写入 `build/maintenance/pipeline-cache-cleanup-latest.json`。

`artifact_cache_cleanup.py` 使用一次性目录清单及当前输入锁。
它仅识别 `.azure/cache/<资产标识>/<指纹>.azcache`。
缓存须具有有效 `AZCACHE1` 或原样载荷 `AZCACHE2` 头及相符长度、指纹。
压缩载荷 `AZCACHE2` 通过 `--zstd-library` 指定项目构建提供的 Zstandard 库，解码并验证单一完整帧的校验和及原始长度。
载荷摘要须与仍保留的原始资产完全一致。

当前工程缓存、Git 跟踪文件、嵌套工作树及链接保持保护。
冗余缓存可在保留任务内按上述证明回收。
每批记录完整路径、缓存头、存活源文件及实际卷余量。
缓存由源资产重新生成，整个任务保持原有必要证据。

目录清单及不匹配证明复用，完整扫描按新增迁移范围安排。
实际释放量以系统卷查询为准。
模型的逻辑大小和文件标识分别统计。
硬链接共享同一文件，容量说明见 [Microsoft 文件链接文档](https://learn.microsoft.com/en-us/windows/win32/fileio/hard-links-and-junctions)。
每日自动任务的状态见[调度收据](artifact-automation.json)。

## 历史空间债务

历史任务与新受管池分别登记。
当前基准、正式原始采集及未提交源码保持各自地址和所有权。
历史重复资产按当前输入、完整恢复覆盖及用途分别处理。
自动审查拒绝的目标保留原状及阻断记录。

专项清理按已审阅的历史范围执行。
`artifact_cleanup.py --run-list` 接收已核验路径清单。
`--legacy-list` 用于已审阅的独立生成目录。
原始正式总归档在历史重复副本处理期间继续保留。

空间来源见[恢复核验](../acceptance/nr/resume-storage-performance.md)。
三个归档任务释放约 2.32 GiB，见[维护记录](../acceptance/nr/archived-p0-maintenance.md)。
历史工作树的两个生成构建释放约 6.89 GiB，源文件完整保留，
见[构建维护](../acceptance/nr/legacy-worktree-build-maintenance.md)。
十月记录见[清理清单](cleanup-2026-10-14.json)
及[后续记录](cleanup-2026-10-26.json)。

十一月十一日的[每日维护核验](../acceptance/nr/daily-maintenance-2026-11-11.md)
记录三批目录处理、实际耗时及开发保护结果。
