# 角色着色调用与存储计数

2026 年 12 月 20 日在 RTX 4060 Laptop 上复核。
使用同一套[三份 Vulkan 抓帧](../2026-12-20-npr-editor/README.md)。
每次按原始 RDC 的 SHA-256 和事件编号连接着色器、绘制及计数。
工作量复核采用 RenderDoc 1.46 的 Vulkan 内建计数。重放与计时分别运行。

## 工作量证据

每份抓帧 121 次绘制和 2 次计算分派。
每次重放取得 123 个事件的 5 类管线计数，合计 615 项。
三份抓帧各重放三次。下表各行的计数在九次重放中相同。

| 区间 | 事件数 | 输入图元 | 顶点着色调用 | 片元着色调用 | 计算着色调用 | 通过的样本 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 角色主绘制 | 12 | 105,954 | 140,078 | 117,061 | 0 | 55,580 |
| 同像素光照 | 1 | 1 | 3 | 2,073,600 | 0 | 2,073,600 |
| 描边 | 1 | 1 | 3 | 2,073,600 | 0 | 2,073,600 |
| 空间抗锯齿 | 1 | 1 | 3 | 2,073,600 | 0 | 2,073,600 |
| 全帧计算分派 | 2 | 0 | 0 | 0 | 4,329,280 | 0 |

角色所有材质槽继续参与本机原生着色流程。
主绘制的 12 次调用是计时区间中的子集，不能据此推算角色的模型三角形总量。
着色调用次数也不能代替每次调用的指令成本。

前置 96 次绘制的输入图元总数为 859,148，通过的样本数为 12,755,915。
九次重放的顶点调用在 857,974 至 857,994 之间，片元调用在 8,763,928 至 8,770,434 之间。
同一份传统路径的抓帧三次重放也得到不同的片元调用数。
其余十个编辑器绘制事件另列。所有类别均在[逐次汇总](summary.json)中保留。
图像与主区间计数一致，只能支持已验证部分的等价。

## 外存计数缺项

| 尝试 | 观察 |
| --- | --- |
| RenderDoc 通用计数 | 每帧列出 14 个条目，其中一项提示缺少 Nsight Perf SDK。通用管线计数可用 |
| 载入 NVIDIA 库后联合查询 | 每帧列出 3340 个条目。选择管线计数、`dram__bytes_read.sum` 与 `dram__bytes_write.sum`。没有返回 DRAM 样本 |
| 分开查询 | 每帧再次取得 615 项管线读数。两项 DRAM 计数仍没有样本 |
| Nsight Graphics 2026.4 独立启动 | GPU Trace Profiler 到达呈现状态后提示 GPU 性能计数器访问不可用。退出码 1，无导出文件 |

使用已核对签名的 Nsight Perf SDK 2025.1 本机库，副本仅放在隔离的重放目录。
首次启动 Nsight 时 Qt 平台插件初始化失败，三次未产生有效会话。
指定工具自带的平台插件并使用默认本机平台后，目标程序进入呈现。
[诊断收据](nsight.json)记录工具版本、实际错误和选项。没有变更系统权限或锁定频率。

根据[原始计数摘录](counters.json.gz)生成的汇总中，`byteSamples` 表示返回的样本个数。
样本数为零时，字节值未知。关于权限边界可查阅 [NVIDIA 说明](https://developer.nvidia.com/ERR_NVGPUCTRPERM)。
现有 O3 能增加桌面角色的管线统计。硬件外存事务及手机上的对等计数仍缺失。

## 角色附件模型

核对同版本的 36 种视图组合抓取清单，场景格式为 97、126、37。
分别对应 `R16G16B16A16_SFLOAT`、`D32_SFLOAT` 和 `R8G8B8A8_UNORM`，单采样。
[角色绘制](../../../../src/scenes/CharacterPipelines.cpp)把颜色与法线格式传给[读取实现](../../../../src/rhi/VulkanLocalReadPass.cpp)。
[光照着色器](../../../../shaders/npr_light.frag)只读取当前像素的两项输入。

限定模型为这两项输入从主绘制写出到补光使用的全帧等效存取。
颜色仅供补光。法线还需供后段读取。屏幕描边不属于同像素光照。
以下数值是模型结果，实际流量还受覆盖率、缓存与压缩影响。

| 情形 | 材质颜色 | 法线 | 合计 | 1080p 等效量 |
| --- | ---: | ---: | ---: | ---: |
| 两输入完整写入并读回 | 16 B/像素 | 8 B/像素 | 24 B/像素 | 47.46 MiB |
| 两输入理想局部复用，法线保留 | 0 B/像素 | 4 B/像素 | 4 B/像素 | 7.91 MiB |

若设备对两条局部路径也完整存取上述输入，则三路均为 24 B/像素。
理想差额 39.55 MiB 只适用于两输入的交换范围。
深度、显示掩码、补光输出、前置绘制及描边的邻域采样均在本模型之外。
原论文球体的 80 与 64 B/像素覆盖另一组缓冲和阶段。

## 复算与采集

在引擎根目录运行[复算程序](../../tools/npr_study/counter_results.py)。
[测试](../../tools/npr_study/test_counters.py)覆盖事件归属、缺失结果与摘要一致性。

```powershell
$t = 'experiments/thesis/tools/npr_study'
$a = 'experiments/thesis/evidence/2026-12-20-npr-counters'
python -B "$t/counter_results.py" $a
python -B "$t/test_counters.py"
```

重新采集先按[角色复核流程](../../tools/npr_study/README.md)获得 trace 与 matrix 两个任务子目录。
令 `$renderdoc` 指向本机 qrenderdoc.exe，`$sdk` 指向已确认来源的 `nvperf_grfx_host.dll`。
可选库保留本地。下面的每次重放分别经过共享队列，使用新的受管输出路径。

```powershell
function Invoke-NprReplayCounters([string] $id) {
    $runName = Split-Path $r -Leaf
    python -B tools/shared_resources.py run --owner npr-study --task $id --run $runName --timeout 600 --command python -B "$t/counters.py" --captures "$r/trace" --renderdoc $renderdoc --output "$r/$id" @args
    if ($LASTEXITCODE -ne 0) { throw "Counter replay failed $id" }
}
Invoke-NprReplayCounters generic
Invoke-NprReplayCounters combined --nvperf $sdk --combined
Invoke-NprReplayCounters separate --nvperf $sdk
```

[采集程序](../../tools/npr_study/counters.py)仅读取指定的三份抓帧。
新抓帧的摘要与事件应同新批次的重放档案核对。
即使后续环境允许取得字节计数，也需先验证采样范围、重放开销和事件覆盖。
