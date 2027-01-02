# AI 协作入口

本仓库的开发规则统一维护于 [AGENT.md](AGENT.md)。开始分析、实现或修改文档前，读取该文件。引擎定位、模块边界和 AI 协作约束适用于整个仓库。

## 自动执行

用户要求持续推进、继续自动执行或完整实施计划时，进入[自主实施模式](AGENT.md#自主实施模式)。
允许按需使用子代理并行调查、实现或复核独立任务。
主代理划分写入范围，统一核对差异、验收和提交。
阶段验收和提交写入进度，随即执行计划内下一项。
单项缺少有效验证路径时，登记阻塞并推进独立任务。
收尾前逐项核对剩余工作，确认完成或记录全部待解除的硬依赖。

## 核心开发原则与 Azure Studio 基线

- **产品定位与 Unity 对齐**：编辑器品牌 `Azure Studio`，面向团队内部使用；默认采用 Unity 原生英文术语并在 Preferences 支持切换繁體中文；单视口 `Scene`（参考 Unreal）；默认四区停靠（`Hierarchy / Scene / Inspector / Project | Console`）；新建项目模板仅保留 `Empty 3D` 与 `Empty 2D`。
- **插件可插拔与“硬盘资产 + 组件挂载”统一心智**：所有创作插件位于 `src/plugins/` 并通过 `Package Manager` 启停，核心 `src/editor/` 零直接 `#include` 或链接插件；统一通过 `EditorPluginContext`、`AssetEditorRegistry` 与 `src/ui/` 公共控件接入——所有插件均采用“硬盘独立资产（`Assets > Create`、双击打开）+ 场景空物体挂载组件（Inspector 一键 `Open in <Editor>`）+ 空状态引导卡片 + 顶部绑定条 + 画布右键协议”闭环；`NprStudy` 保持独立插件并确保答辩工程可打开。
- **架构洁癖、防呆与零退化红线**：优先沉淀通用引擎架构与自动化工具，严禁写项目硬编码/史山/平行重复系统；严禁破坏既有组件序列化 ID 与项目格式兼容性；零死按钮（每次点击必有反馈或禁用提示）；路径/端口/分支等易错项防呆或只读；交付必过增量编译 + `python tools/cli/maintenance/check_module_boundaries.py --build-dir build/ninja-msvc-release`（0 violations）+ 相关自动化测试。
- **多线并行与提交流程**：由主控对话按互斥文件边界拆分为独立任务，交由多条 GPT Persistent 对话并行实施；只 stage 本次任务文件，不误提交无关历史改动。

## 文档阅读顺序

1. 开发规则与架构底线：[AGENT.md](AGENT.md)
2. 文档总入口：[docs/index.md](Project/AzureRender/docs/index.md)
3. 现行总计划：[开发总计划](Project/AzureRender/docs/plans/azure-engine-plan.md)
4. 现行能力与限制：[项目现状](Project/AzureRender/docs/project-status.md)
5. 源码导航：[源码导航与检索](Project/AzureRender/docs/development/source-navigation.md)
6. 历史借鉴依据：[gkNextEngine 评估](Project/AzureRender/docs/research/2026-10-06-gknextengine.md)与[引擎实施计划](Project/AzureRender/docs/plans/2026-10-06-engine-evolution.md)
