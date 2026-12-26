# 分层管线验收夹具

主入口为 `project.azureproject`，对照入口为 `reference.azureproject`。
两个关卡共用三层图元、点光源和 RmlUi 控件。
对照关卡将天气和离焦倍率设为零。
相机、差分、灯光和输入采用同一份节点数据。

配色、差分和法线取自公共测试模型中的三张 2×2 PNG。
遮罩取自 CC0 纹理共享夹具的 2×2 棋盘格。
两层色片共用法线与遮罩。
显示面板和存档操作由公共演出脚本驱动。

## 采样位置

表内时间均从进入对应节点起算。
画布为 640 × 360，时间参考为每秒 60 帧。

| 节点 | 采样时刻 | 检查内容 |
| --- | --- | --- |
| `pan` | 0 秒 | 点光位于 (100, 90, 500)，色片采用基础图。 |
| `pan` | 0.75 秒，第 45 帧 | 相机偏移 24，前景切到差分 1。中景视差倍率为 0.4，前景为 1。 |
| `pan` | 1 秒，第 60 帧 | 相机偏移 32，点光移至 (300, 115, 500)。前景恢复基础图。 |
| `pick` | 文字显示完毕 | 按 1 进入湿态，按 2 进入干态。 |
| `rain` | 0.5 秒，第 30 帧 | 雨量为 0.4。此时保存可检查过渡中途恢复。 |
| `rain` | 1 秒，第 60 帧 | 雨量为 0.8，焦点移到深度 0.8，前景切到差分 1。 |
| `dry` | 进入节点 | 雨量为零，焦点位于中景，前景采用基础图。 |

空格补全文字或继续，A 切换自动播放。
S 保存当前节点，L 恢复节点时间、分支变量和过渡。
鼠标可通过面板执行相同操作。

## 验证入口

从引擎根目录执行内容检查。
脚本核对两份入口、资源字节和 RmlUi 动作。
它使用宿主 Lua 库驱动实际演出脚本。
存档接口在此检查中使用内存记录。

```powershell
build/reinstall-environment/venv/Scripts/python.exe -B examples/layered-pipeline/check.py build/ninja-msvc-release/lua.dll
```

主机验收使用以下命令。
将项目文件名换为 `reference.azureproject` 可打开对照关卡。

```powershell
build/ninja-msvc-release/AzurePlayer.exe --project examples/layered-pipeline/project.azureproject --width 640 --height 360
build/ninja-msvc-release/AzureRender.exe --editor --project examples/layered-pipeline/project.azureproject
```

工作台打开 `Render Pipeline Workbench`，选择 `2D Layers`。
在同一节点检查基础色、法线、遮罩和深度预览。
返回合成视图，对照雨量与离焦对两层色片的影响。
