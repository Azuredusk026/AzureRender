# 项目现状

> 文档类型：状态概览
> 状态：生效
> 更新日期：2026-12-31
> 适用范围：Windows x64、Vulkan 编辑器与独立 Player

AzureRender 在 `main` 维护一套运行时和渲染器。
编辑器按工程装配制作工具，独立 Player 不链接编辑器和 ImGui。
源码发行范围见[发行审计](acceptance/release/2026-12-31-engine-audit.md)。
[源码与 Studio 验收](acceptance/release/2026-12-31-clean-source-release.md)以提交 `18506e32f` 为基线。
独立源码默认配置通过 90 项 CTest。含托管脚本与 Slang 模块的配置通过 97 项。
两次模块边界检查均为 0 违规。Studio 启动器为当前进程提供 CoreCLR 9.0.22。
安装版实测七个插件的 128 种启用组合。面板和命令按项目清单装卸，未发现名称冲突或卸载残留。

## 渲染管线和资源

| 能力 | 已验证范围 | 使用边界 |
| --- | --- | --- |
| [URP 风格的管线](architecture/render-pipeline.md) | 每个视图拥有管线实例。功能按事件声明通道，RenderGraph 按读写依赖安排执行 | 原生 Vulkan 实现。Unity 的自定义 Render Feature 和脚本需单独适配 |
| [相机栈](architecture/camera-stack.md)与[体积](architecture/volume-components.md) | 主视图、纹理目标、叠加顺序和按层筛选的后期参数可组合 | 按[视图与网格验收](acceptance/a2-view-execution-2026-12-31.md)核对逐帧结果 |
| [工作台](architecture/render-workbench.md) | 检查实时帧图、资源依赖和通道耗时，试用草稿预设 | 预览覆盖与关卡保存各有独立入口 |
| [PSO 缓存](runtime/pipeline-cache-checkpoints.md) | 按设备、驱动、着色器和配置校验磁盘缓存。损坏或失配时重新创建 | 安装版按项目保存。驱动反馈决定能否统计命中 |
| [预热和热重载](../tests/PerformanceAndReload.md) | 延迟视图可分帧上传纹理。开发进程可后台编译着色器并替换管线和材质 | 开启 `AZURERENDER_LIVE_RELOAD` 需要匹配的开发清单和 SDK。失败保留活动版本 |

[材质与光照](runtime/stylized-toon-material.md)、[环境库](runtime/environment-assets.md)、
[浅海](acceptance/ocean/2026-12-26-lagoon.md)和[颗粒地表](runtime/granular-surface.md)各有场景验收。
[短毛](runtime/mesh-strands.md)支持节点整体运动，蒙皮和长发自碰撞尚未接入。

## 编辑器和插件

[编辑器回放](../tests/python/editor-experience.md)覆盖 F2 原地改名、子树复制粘贴与资源新建。
`Ctrl+K` 可搜索双语命令、面板、对象和资源。
通知、禁用原因与设置保存结果可在界面查看。

[插件工厂](architecture/editor-plugins.md)随应用编译，项目通过 `plugins` 数组选择实例。
未声明时保持关闭。切换工程时释放原面板和项目服务。
主仓库 `AZURE_EDITOR_PLUGINS` 默认列出下表前五个目标。纯净源码默认编译全部七个。

| 项目标识 | 功能与限制 |
| --- | --- |
| `narrative` | [叙事写作](architecture/narrative-commands.md)、[舞台演出](architecture/narrative-stages.md)与[同场景玩法](architecture/narrative-gameplay.md)。Player 使用运行时模块 |
| `ui-editor` | [层级、组件、视口排版与多语言试看](acceptance/ui-editor/2026-12-31-ui-editor.md)。界面文档单独保存 |
| `unity_import` | [导入向导](../tools/importers/unity/README.md)扫描、编译并诊断 Unity 文本资产。外部脚本及任意着色器不保证兼容 |
| `animator_graph` | [多层状态机](../src/plugins/animator_graph/README.md)编辑、连线与播放观察。运行时展示合并后的采样权重 |
| `audio_mixer` | [多总线混音](../src/plugins/audio_mixer/README.md)、电平监视和受控试听。独奏只影响试听 |
| `vfx-editor` | [发射器、粒子池与寿命曲线](../src/plugins/vfx_editor/README.md)。叙事占用场景预览时，粒子面板保留编辑功能，独立预览时钟不可用 |
| `material-graph` | [材质节点、局部体积拖拽与相机栈预览](../src/plugins/material_graph/README.md)。普通启动和 Player 使用烘焙贴图。动态预览需要工程专用的着色器热重载配置 |

[夜航信标](../examples/studio-starter/README.md)在一个工程里串联叙事、界面、动画与混音。
工程清单可另行启用导入、粒子和材质工具。

## 脚本与发布

- [Lua 与运行时服务](runtime/scripts-gameplay.md)支持场景装配。[可选托管原型](tutorials/managed-scripts.md)使用 .NET 9。
- [CoreCLR 增量编译](../tests/PerformanceAndReload.md#c-自动增量构建)已验证成功发布与失败回退。桌面编辑器尚未接入空闲轮询。
- [Windows 游戏发布](runtime/game-publishing.md)支持挂载复制、独立启动自检、目录和 ZIP 复验。项目素材按授权范围分发。

## 验收边界

[插件窗口回放](../tests/plugins/README.md)和[视觉小说验收](acceptance/visual-novel/README.md)说明具体测试工程。
应用缓存、驱动缓存和视图工作量都会影响启动时间。
在 RTX 4060 Laptop GPU 上用「夜航信标」启用七个插件，五组[启动对照](acceptance/release/2026-12-31-clean-source-release.md#pso-缓存对照)从创建进程计至六帧后工作区响应。
空应用缓存中位数为 1,949.971 毫秒，读缓存为 1,777.404 毫秒。
单机结果只适用于记录中的设备、版本与输入。

[开发总计划](plans/azure-engine-plan.md)维护后续顺序。
早期编号与记录见[阶段状态表](plans/current-stage-status.md)和[现状快照](history/2026-12-26-planning/project-status.md)。
