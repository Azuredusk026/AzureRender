# 论文三路径基准

## 2026 年 12 月 25 日复测

[双设备复测](tools/remeasure/README.md)给出小米 14 应用内 Turnip 和 RTX 4060 Laptop 的采集与复算方法。
本轮完成 40 个球体区组，保留 120 次启动的计时数据。
小米原厂驱动的资格探测与第三方驱动下的计时分开记录。
同一台笔记本完成角色定镜和交错试验，分别保留 60,000 和 34,560 帧。
[角色核对工具](tools/remeasure/audit_character.py)复算图像、抓帧、计时与交互记录。
论文和原始记录按[材料说明](docs/materials.md)在本地管理。

本地 `materials/final-rewrite-v4/` 保存 73 页正式复测稿、56 页阅读副本和八份 CSV。
[核对步骤](delivery/2026-12-25-remeasurement/README.md)覆盖本次测量数据、插图、表值和页码。
复测稿采用两台实测设备的完整记录。历次研究的统计表和答辩材料按原日期查阅。

## 基准入口

本目录属于论文独立实验目标。
源码基点为 `3f9c745`。
论文材料见[课程与研究材料说明](docs/materials.md)。
基准实施与验收见[执行计划](docs/execution.md)。

## 历次研究与复验

[六章研究问题与结果补正稿](docs/paper/六章审阅稿校订清单.md)按论文页码列出研究问题、图表、实验证据和参考文献来源。
[12 月 21 日修订稿](delivery/2026-12-21-revision/README.md)保留原稿索引与共用复核方法。
[远端开发快速上手](docs/remote-quickstart.md)提供从检出到离线复算的操作步骤。
公开检出可复算 107 行数据并重绘四幅新增插图。
[排程敏感性分析](evidence/2026-12-22-schedule/README.md)从同一批匿名测量重建原始计划，复核 32 项设备内检验和三项按负载等权汇总的描述量。
完整 Word、PDF 和课程原件按[材料说明](docs/materials.md)在本地管理。
本地 `materials/README.md` 索引 40 份原件、73 页研究问题与结果补正稿、各版校样、14 周日志草稿和 17 页英文答辩材料。
[摘要与六章核对工具](delivery/2026-12-21-revision/excerpt.py)按页首标题识别范围，核对书签、页码标签、文字、位置和图像。
本地 `materials/decision-prep/` 统一存放 56 页范围副本、当前答辩文稿及可填写的双面排练表。
第 1.6 节区分开题预测和可检验的关联。第 3.4、4.9 和 5.2 节分别说明暂停记录、片元计数范围和缓存查询条件。
[答辩数据核对](docs/paper/六章审阅稿校订清单.md#答辩图表的分母与单位)给出各负载下的接口比较，说明 GPU 时间变化率和 CPU 录制差的计算方法。
12 月 22 日稿的参考文献独立列于附录前。表 A.1 按设备和指标列出全部 32 项排程复算结果。
公开写作可直接使用[章节与图表定位](docs/paper/六章审阅稿校订清单.md#章节与图表定位)和[数值摘录](delivery/2026-12-21-revision/review-data.json)。

本目录提供独立 Vulkan 基准、资格检查和原始数据复算。
[答辩与论文修订方案](docs/paper/答辩与论文修订方案.md)对应开题目标、六章修改和采集边界。
[实验状态](docs/status.md)区分各次采集与论文审阅稿。
[答辩工程](../../projects/npr-study/README.md)提供同一角色的三个场景与研究面板。
[演示提纲](../../projects/npr-study/答辩演示.md)对应现场陈述、操作顺序与答问。
[六章校订清单](docs/paper/六章审阅稿校订清单.md)列出图表、判据、修改顺序及交件检查。
[答辩版验收](evidence/2026-12-20-npr-live/README.md)核对发布程序、材质、命令、视口和输入。
[窗口诊断](evidence/2026-12-20-npr-display/README.md)核对显示查询和主机长间隔。
[启动验收](evidence/2026-12-20-npr-launch/README.md)记录真实控件回放、长帧与适用范围。
[角色管线](docs/character-paths.md)说明完整材质、同像素读取和计时边界。
[角色验收](evidence/2026-12-20-npr-editor/README.md)提供原生对照、图形捕获与连续帧复核。
[球体负载](docs/workload.md)定义几何、卡通着色与邻域轮廓。
[公开场景](docs/scenes.md)用于复核附加实验和画面。

[桌面实验记录](docs/demo-report.md)列出头盔的存储对照及复算命令。
[Android 部署](docs/mobile.md)说明 ARM64 资格和采集入口。
[历史交接表](docs/fyp-demo.md)与[描边研究设计](docs/paper/角色描边与渲染成本研究设计.md)保留为方案演变记录。
论文题目、目标与假设以开题原文和明确确认的修改为准。

## 移动端实验

当前移动端数据来自 Pixel 7（Mali-G710）。[实验记录](evidence/2026-12-19-pixel7/README.md)列出四组负载的实测结果、设备资格和构建方式。
[条件表](evidence/2026-12-19-pixel7/condition-summary.csv)按五个独立进程汇总每个条件。以下命令只读复算并核对两张归档表。

```powershell
python -B evidence/2026-12-19-pixel7/verify.py
```

## 构建入口

在本工作树的引擎目录检查本次预计新增字节数。
通用工具使用分支的 `build` 目录和任务索引。
受管任务可传入 `--run <任务目录>` 核对状态和预留量。
同卷工作树共用压力请求，实际回收由空间维护线执行。

```powershell
python -B tools/artifact_budget.py --planned-bytes 262144
if ($LASTEXITCODE -ne 0) { throw '论文写入预算检查失败' }
```

2026 年 11 月跨平台采集的目录位于主工作树，原始构建由主索引保护。
其[续跑入口](docs/resume.md)使用论文专用包装器定位该索引。

本目录的 CMake 工程独立配置。
它使用 C++17 与既有 Vulkan SDK。
构建输出保存到已登记的 D 卷受管任务。
编译和 GPU 操作通过统一租约入口执行。

```powershell
cmake -S experiments/thesis -B <受管任务>/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build <受管任务>/build --parallel 2
ctest --test-dir <受管任务>/build --output-on-failure
```

基准程序为 `AzureThesisBenchmark`。
`--path` 接受 `traditional`、`subpasses` 及 `drlr`。
`--shaders` 指定构建生成的着色器目录。
`--output` 指定受管任务内的结果目录。

```powershell
AzureThesisBenchmark --path drlr --gpu NVIDIA --width 1920 --height 1080 --complexity low --shaders <构建目录>/shaders --output <任务目录>/pilot --warmup 3 --frames 12 --validation
```

独立捕获可配置 `THESIS_RENDERDOC_DIR`。
运行时用 `--renderdoc` 指定官方动态库。
`--capture` 指定任务目录内的捕获文件前缀。
捕获进程单独设置 RenderDoc 层路径及启用环境。

程序输出逐帧时间、实际调用数及最终图像。
默认宿主采用离屏渲染及逐帧完成等待。
配置既有 `THESIS_GLFW_DIR` 可构建呈现能力。
`--present` 启用隐藏窗口及独立交换链呈现。
呈现工作时间在结果中单独记录。
正式数据需补充环境资格及冻结清单。

## 证据范围

设备查询证明功能与资源能力。
实际路径还需命令、着色器及运行检查。
正式矩阵在设备资格与试运行后冻结。
现有第一章、第四章及预备数据按原状态引用。

[2026 年 12 月 13 日审阅稿统计复核](evidence/2026-12-13-review/README.md)列出前三轮和执行顺序分组的结果。
[论文与答辩准备](delivery/2026-12-13/答辩准备.md)提供章节定位、实验复算和提交复核说明。
