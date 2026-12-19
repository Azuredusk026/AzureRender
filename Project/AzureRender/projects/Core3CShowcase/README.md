# 第三人称物理游乐场

沿中道跑上台阶，穿过门框，再从高台跳下。换到装卸区，往前走就能推动橙色箱子。两张地图都用 UE5 第三人称模板里的 Manny，方便在同一套动作下比较脚步、镜头和碰撞。

## 运行

在 AzureRender 目录打开 PowerShell。两条命令分别启动游乐场和装卸区。

```powershell
$bin = Resolve-Path .\build\ninja-msvc-release
& "$bin\AzurePlayer.exe" --project .\projects\Core3CShowcase\project.azureproject --resource-root $bin
& "$bin\AzurePlayer.exe" --project .\projects\Core3CShowcase\loading-bay.azureproject --resource-root $bin
```

单击窗口捕获鼠标。W、A、S、D 相对镜头移动，Shift 加速，空格跳跃。站稳后按 Q 或 E 向左或向右转身。

移动鼠标环看，滚轮调整距离，Esc 释放鼠标。立柱旁适合观察镜头靠近角色和恢复距离的过程。

## 本机资源

首次使用需要本机安装 Unreal Engine 5.8、第三人称模板、Python 3、NumPy 和 FFmpeg。以下命令按本机路径调整 `$ue` 和 `$ffmpeg`。处理过程在独立的临时 UE 工程中进行，原工程保持原样。

```powershell
$ue = 'D:\UE\UE_5.8'
$ffmpeg = 'ffmpeg'
$run = python -B tools/artifact_cleanup.py --new-run manny-import --planned-bytes 2147483648
if ($LASTEXITCODE) { throw '创建导入目录失败' }
python -B tools/artifact_maintenance.py run --run (Split-Path $run -Leaf) --timeout 900 --command python -B tools/mannequin/prepare.py --run $run --ue-root $ue --ffmpeg $ffmpeg --install
if ($LASTEXITCODE) { throw '请查看导入目录中的日志' }
python -B tools/mannequin/test_mannequin.py
if ($LASTEXITCODE) { throw '角色校验失败' }
python -B tools/artifact_cleanup.py --finish $run
```

[导入工具](../../tools/mannequin/prepare.py)默认读取 UE 的 `Templates/TemplateResources/High/Characters/Content/Mannequins`。也可用 `--mannequins` 指定本机 UE 工程的 `Content/Characters/Mannequins`。导入记录 `sources.json` 保存源文件和产物的 SHA-256。重新导入前应保存对本机示例目录的手动修改。

| 场景 | 相对 AzureRender 的工程入口 | 观察位置 |
| --- | --- | --- |
| 游乐场 | `projects/Core3CShowcase/project.azureproject` | 台阶、坡道和高台 |
| 装卸区 | `projects/Core3CShowcase/loading-bay.azureproject` | 箱子和立柱 |
| Sky Steps | `assets_public/platformer/project.azureproject` | 金币、移动平台和检查点 |
| 探索关 | `assets_public/exploration/project.azureproject` | 起点右侧的蓝色向导 |
| 庭院 | `assets_public/third_person/game/project.azureproject` | 跟随相机与交互 |

游乐场和装卸区共用 `assets/manny.glb`。探索关、Sky Steps 和庭院固定读取各自的 `.azure/manny/assets`。向导与主角采用同一骨架，向导使用蓝色材质和待机动作。

首次使用或清理本机角色目录后，先执行上面的导入命令。缺少资源时，打开工程、新建示例和打包都会停止。自动化测试单独使用构建目录里的参考工程。

模型、纹理和基础动作来自 Epic Games 的 [UE5 第三人称模板](https://dev.epicgames.com/documentation/zh-cn/unreal-engine/third-person-template-in-unreal-engine)。本机导入的资源留在本机，仓库保存工具、工程配置和回放输入，作品集展示实机录屏和截图。

## 步态与跳跃

Manny 使用 `SKM_Manny_Simple` 的 89 个蒙皮关节和两组材质。导入器保留每个顶点权重最大的四个关节并归一化权重。[人形映射](rig.json)与[动画图](assets/manny.json)共同定义骨骼路径、足底探针和各段动作的采样时机。

行走和跑步各取一个完整周期，左脚落地时对齐。起跳、腾空和落地分别采样三个片段。站立转身取自行走片段，由[转身脚本](assets/turn.lua)在 1.67 秒内调整朝向。移动或起跳可打断转身。

碰撞和刚体求解使用 Jolt Physics，骨骼动画采样使用 ozz-animation。

## 验收回放

[游乐场输入](replay/course.json)含 12 项操作，覆盖 766 帧。[装卸区输入](replay/loading-bay.json)含 10 项操作，覆盖 490 帧和全部八个动作片段。两段均以每秒 60 帧回放。装卸区记录 `box-a` 起点和终点的水平距离。

```powershell
$root = Resolve-Path .\projects\Core3CShowcase
$bin = Resolve-Path .\build\ninja-msvc-release
$run = python -B tools/artifact_cleanup.py --new-run manny-replay --planned-bytes 67108864
if ($LASTEXITCODE) { throw '创建回放目录失败' }
foreach ($route in 'course', 'loading-bay') {
    $entry = if ($route -eq 'course') { 'project' } else { 'loading-bay' }
    python -B tools/artifact_maintenance.py run --run (Split-Path $run -Leaf) --timeout 300 --command "$bin\AzurePlayer.exe" --project "$root\$entry.azureproject" --resource-root $bin --game-actions "$root\replay\$route.json" --headless --fixed-frame-step --capture-fps 60 --smoke-frames $(if ($route -eq 'course') { 766 } else { 490 }) --runtime-report "$run\$route.json"
    if ($LASTEXITCODE) { throw "回放失败 $route" }
}
python -B tools/mannequin/test_mannequin.py --reports $run
if ($LASTEXITCODE) { throw '回放校验失败' }
python -B tools/artifact_cleanup.py --finish $run
```
