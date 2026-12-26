---
name: azurerender-artifact-maintenance
description: 按天维护 AzureRender 项目生成物、控制空间预算及执行目录收尾。用于项目目录清理和产物管理。
---

# AzureRender 目录维护

先读取[项目维护规则](../../../Project/AzureRender/tools/skills/azurerender-artifact-maintenance/SKILL.md)。
按该规则执行轻量查询、每日回收和任务收尾。
规则、脚本、数据及恢复包均位于 D 盘项目目录。
批次复用 Git 跟踪前缀索引，按完整路径边界核对保护。
维护入口分批核验，连续回收全部符合条件的产物。
实盘低于 100 GiB 时登记共享压力请求。
请求持续到实盘严格高于 150 GiB。
长期保留统一登记至 `build/maintenance/pinned-runs.json`。
