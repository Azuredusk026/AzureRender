# 渲染图示例

用 [main.cpp](main.cpp) 观察一帧从光源分桶到曝光统计的调度。
直接在浏览器打开 [inspect.html](inspect.html) 即可检查两份内置的编译结果。
页面可离线使用。选择通道后，左右两侧列出直接依赖和具体资源。

## 独立构建

准备 CMake 3.20 以上版本、支持 C++17 的编译器和 Vulkan 头文件。
设置 `VULKAN_SDK` 或向 CMake 传入 `-DVulkan_INCLUDE_DIRS=<头文件目录>`。
示例只编译图模块，运行时无需创建图形设备。
下列命令从引擎或审阅包根目录执行。

```powershell
cmake -S examples/render-graph -B build/graph -DCMAKE_BUILD_TYPE=Release
cmake --build build/graph --config Release
ctest --test-dir build/graph -C Release --output-on-failure -V
```

独立构建的第三项测试 `AzureGraph.ScheduleCheck` 检查调度结果。
它枚举三个通道对三个资源的无访问、读和写，共 19,683 种组合。
每种组合再检查四组显式依赖和三种输出选择，共 236,196 例。
其中 138,801 例可执行，97,395 例检测到环。

[判定程序](check_schedule.cpp)逐对检查资源冲突，再计算传递闭包。
它逐项核对执行顺序、可见通道、队列、资源寿命和依赖原因。
若有差异，程序输出访问矩阵编号、显式依赖编号和输出选择。

引擎的主构建树提供单队列和双队列示例。

```powershell
tools\msvc_env.bat cmake --build build/ninja-msvc-release --target AzureGraphExample
tools\msvc_env.bat ctest --test-dir build/ninja-msvc-release -R "^AzureGraph\." -V
```

## 执行顺序与内存

编译器以直方图为输出，保留分桶、着色和曝光统计。
`inspect tiles` 只读取分桶结果，没有下游需要它，因此被裁剪。
声明编号与执行位置分别计数，首项均为 0。

| 资源 | 首次至末次使用 | 单队列槽位 | `--split-queues` 槽位 |
| --- | --- | ---: | ---: |
| `light tiles` | 0 至 1 | 0 | 0 |
| `histogram` | 2 至 2 | 0 | 1 |

单队列允许两个同规格、寿命互斥的临时缓冲区共用槽位。
跨队列示例向编译器传入两个不同的队列族编号。
它生成所有权交接，并为两个缓冲区分别规划槽位。
此处的编号是调度输入，程序只检查编译结果。

## 查看播放器的一帧

完整播放器支持 `--render-graph-output`。
在已有的项目启动命令后加入该参数，并提供一个新文件路径。
记录时机是主视图录制完成之后。多帧运行只写入一次。

```powershell
$run = python -B tools/artifact_cleanup.py --new-run graph-report --planned-bytes 33554432
build\ninja-msvc-release\AzurePlayer.exe --project assets_public/gameplay/project.azureproject --headless --smoke-frames 3 --render-graph-output "$run/view.json"
```

将 `view.json` 拖入查看器。可按通道名和资源名查找。
选择“显示全图”可以查看初始释放和最终获取。
横线表示实际发生访问的区间。槽位只在本次图编译内有意义。
结束检查后执行 `python -B tools/artifact_cleanup.py --finish $run`。

页面接受版本 1 和 2 的报告，文件上限 16 MiB。
版本 2 保留原有字段，并增加 `groups` 和每条边的 `sync`。
通道的 `groupId` 和 `subpassIndex` 对独立通道均为 `null`。
组内按成员顺序列出交接、输入映射和同步范围。
读取版本 1 时按无分组信息处理。
单份报告可显示 8,192 个通道和 32,768 个资源。
通道与资源名可能包含项目内容，分享前应检查名称。
