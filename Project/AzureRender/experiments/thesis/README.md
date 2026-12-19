# 论文三路径基准

本目录属于论文独立实验目标。
源码基点为 `3f9c745`。
论文材料位于 `D:/Assigment/2609/FYP2`。
基准实施与验收见[执行计划](docs/execution.md)。

## FYP 研究与答辩程序

[答辩程序任务表](docs/fyp-demo.md)列出实施与验收范围。该页包含三分钟演示、程序边界、数据约定与验收步骤。
[研究设计](docs/paper/角色描边与渲染成本研究设计.md)说明样例选择、四组对照和研究假设。[实施记录](docs/demo-report.md)列出平台与证据。

Windows 默认构建 `AzureThesisDemo`，仅构建离屏目标时传入 `-DTHESIS_DEMO=OFF`。
在本目录安装 NumPy 与 Pillow 后准备[公开场景](docs/scenes.md)。
以下命令在 thesis 目录执行。`$r` 指向受管任务，`$b` 指向其 build 子目录。
[公开包说明](delivery/demo.md)提供按键、三分钟主线与设备边界。
[本机角色](docs/private-scene.md)独立于公开包。

```powershell
python -B tools/scene_pack.py "$r/assets" "$b/scenes" --download
python -B tools/scene_pack.py "$r/assets" "$b/scenes" --fox --download
python -B tools/replay.py $b "$b/replay"
python -B tests/visual.py $b "$r/helmet" --scene helmet
python -B tests/window.py "$b/AzureThesisDemo.exe" "$r/window"
& "$b/AzureThesisDemo.exe"
```


[头盔实验与复算](docs/demo-report.md)提供桌面批次及配对结果。
[Android 部署](docs/mobile.md)说明 ARM64 资格和采集入口。

## 移动端实验

当前移动端数据来自 Pixel 7（Mali-G710）。[实验记录](evidence/2026-12-19-pixel7/README.md)列出四组负载的实测结果、设备资格和构建方式。
[条件表](evidence/2026-12-19-pixel7/condition-summary.csv)按五个独立进程汇总每个条件。以下命令在独立副本中复算统计表。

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
