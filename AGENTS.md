# AI 协作入口

本仓库的开发规则统一维护于 [AGENT.md](AGENT.md)。开始分析、实现或修改文档前，读取该文件。引擎定位、模块边界和 AI 协作约束适用于整个仓库。

## 自动执行

用户要求持续推进、继续自动执行或完整实施计划时，进入[自主实施模式](AGENT.md#自主实施模式)。
允许按需使用子代理并行调查、实现或复核独立任务。
主代理划分写入范围，统一核对差异、验收和提交。
阶段验收和提交写入进度，随即执行计划内下一项。
单项缺少有效验证路径时，登记阻塞并推进独立任务。
收尾前逐项核对剩余工作，确认完成或记录全部待解除的硬依赖。

## 文档阅读顺序

1. 开发规则与架构底线：[AGENT.md](AGENT.md)
2. 文档总入口：[docs/index.md](Project/AzureRender/docs/index.md)
3. 现行总计划：[开发总计划](Project/AzureRender/docs/plans/azure-engine-plan.md)
4. 现行能力与限制：[项目现状](Project/AzureRender/docs/project-status.md)
5. 源码导航：[源码导航与检索](Project/AzureRender/docs/development/source-navigation.md)
6. 历史借鉴依据：[gkNextEngine 评估](Project/AzureRender/docs/research/2026-10-06-gknextengine.md)与[引擎实施计划](Project/AzureRender/docs/plans/2026-10-06-engine-evolution.md)
