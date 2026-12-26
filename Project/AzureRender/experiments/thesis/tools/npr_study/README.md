# 角色研究复核

在引擎根目录运行。日常演示使用[工程入口](../../../../projects/npr-study/README.md)。
以下流程用于单独验收。准备 MSVC Release 编辑器、Vulkan SDK 和本机角色输入。
像素复核需 Python、NumPy 和 Pillow。离线计时与重放记录复算只需 Python 标准库。

## 输入与输出

`$r` 是已通过预算检查的新任务目录。每项测试使用独立的空路径。
本机正式复核副本与共享编译输出分开。复测新编译时请显式指定可执行文件。
图像、计时和重放应在同一套程序与着色器下完成。
原生对照副本随工程清单复制可选表情文件。复核采集默认使用原待机姿态。

```powershell
$t = 'experiments/thesis/tools/npr_study'
$exe = 'dist/npr-study-editor/AzureRender.exe'
python -B projects/npr-study/verify.py --local
python -B "$t/test_portrait.py"
python -B "$t/evidence.py" experiments/thesis/evidence/2026-12-20-npr-editor
python -B "$t/test_review.py"
```

## 重新采集

按引擎共享资源流程逐项执行。以下函数使用已有任务的名称和预算。
设备选择、驱动、窗口尺寸和环境变量随记录保存。
答辩机按启动脚本禁用隐式层。验证进程显式加入 Khronos 验证层。
采集时保持窗口可见且无遮挡，避免同时运行其他 GPU 工作负载。

```powershell
function Invoke-NprStudyReview([string] $name, [string] $mode) {
    $runName = Split-Path $r -Leaf
    python -B tools/shared_resources.py run --owner npr-study --task $name --run $runName --timeout 2400 --command python -B "$t/run.py" $mode --exe $exe --output "$r/$name" @args
    if ($LASTEXITCODE -ne 0) { throw "Review failed $name" }
}

Invoke-NprStudyReview images images
Invoke-NprStudyReview valid validate
Invoke-NprStudyReview ui ui --width 1366 --height 768
Invoke-NprStudyReview matrix matrix
Invoke-NprStudyReview native3 reference
Invoke-NprStudyReview material3 material
python -B "$t/audit.py" images "$r/images"
python -B "$t/audit.py" images "$r/valid"
python -B "$t/audit.py" ui "$r/ui"
python -B "$t/audit.py" matrix "$r/matrix"
python -B "$t/audit.py" material "$r/material3" --reference "$r/native3"
```

原生对照只修改受管目录的临时副本。关闭两侧背景后比对相同机位的 Material 输出。
回放通过原生编辑操作与控件完成。场景本身保留三个镜头。
命令帧号从 1 起算，截图文件从 0 起算。

```powershell
Invoke-NprStudyReview live pace --switch --show
Invoke-NprStudyReview screen pace --switch --show --present-timing
Invoke-NprStudyReview sustained pace --switch --show --cycles 6 --frames 7200 --present-timing
Invoke-NprStudyReview profile pace --path 0 --pass-profile --frames 300
Invoke-NprStudyReview validClock validate-present --show --frames 150 --path 2
foreach ($name in 'live','screen','sustained','profile') {
    python -B "$t/audit.py" pace "$r/$name"
}
```

`probe.py` 另启一个编辑器进程，采集六轮操作并观察独立进程的唤醒间隔。
使用同一共享队列，将命令换成以下任一项。两项结果属于诊断记录。

```powershell
python -B "$t/probe.py" --exe $exe --output "$r/probe"
python -B "$t/probe.py" --exe $exe --output "$r/probeClock" --present-timing
```

## 图形捕获

`$renderdoc` 指向本机 RenderDoc 1.46 的 `qrenderdoc.exe`。
工具只捕获本次启动的编辑器，不附加到已有进程。
原始抓帧约占 1.5 GB，含角色资产。重放后仅归档不含原始图像的命令和散列。

```powershell
Invoke-NprStudyReview trace trace --renderdoc $renderdoc
python -B "$t/audit.py" replay "$r/trace"
```

需要单独重放时，使用 `replay --captures "$r/trace"` 并另选输出路径。
验证层、抓帧、分遍时间戳和持续呈现查询分别运行。
[验收归档](../../evidence/2026-12-20-npr-editor/README.md)说明执行结果、缺项和计时边界。

## 角色预实验与诊断

各批使用独立记录。复算顺序如下。

1. [固定机位](../../evidence/2026-12-20-npr-blocks/README.md)按十二组独立进程核对局部与整帧的配对差。
2. [计数器](../../evidence/2026-12-20-npr-counters/README.md)核对三份重放的着色调用，另记外存观测权限。
3. [同进程切换](../../evidence/2026-12-20-npr-switches/README.md)按六次进程启动核对时段、次序与命令窗口。
4. [答辩窗口节奏](../../evidence/2026-12-20-npr-pacing/README.md)核对主机长间隔、输出阶段与上限选择。
5. [启动与面板](../../evidence/2026-12-20-npr-launch/README.md)核对自动窗口尺寸、控件按下、机位与帧标签。
6. [显示查询对照](../../evidence/2026-12-20-npr-display/README.md)比较同一组着色器下的两种窗口更新方式。
7. [光标对照](../../evidence/2026-12-20-npr-cursor/README.md)核对指针查询、长间隔和主机等待。
8. [答辩入口](../../evidence/2026-12-20-npr-live/README.md)复核启动脚本、发布版图像、同步验证、抓帧和场景切换。
9. [进程监测](../../evidence/2026-12-20-npr-rehearsal/README.md)定义并发和独立运行的分组条件。

```powershell
$t = 'experiments/thesis/tools/npr_study'
$a = 'experiments/thesis/evidence'
python -B "$t/fixed_results.py" "$a/2026-12-20-npr-blocks"
python -B "$t/counter_results.py" "$a/2026-12-20-npr-counters"
python -B "$t/switch_results.py" "$a/2026-12-20-npr-switches"
python -B "$t/host_intervals.py" "$a/2026-12-20-npr-pacing"
python -B "$t/launch_results.py" "$a/2026-12-20-npr-launch"
python -B "$t/display_replay.py" audit "$a/2026-12-20-npr-display"
python -B "$t/cursor_trace.py" "$a/2026-12-20-npr-cursor"
python -B "$t/live_review.py" "$a/2026-12-20-npr-live"
```
