# Azure Studio 窗口回放

本组测试面向 Windows x64 Release 编辑器。测试在受管目录中复制项目，每次启动都指定独立的 `AZURERENDER_EDITOR_CONFIG`。测试通过编辑器输入接口和发往测试进程窗口的 Windows 消息驱动真实控件。验收时交叉核对窗口标题、停靠状态、场景数据与日志。

## 工作区与菜单

入口为 [工作台回放](test_studio_gui.py)、[编辑器交互回放](test_editor_experience.py) 和 [停靠与缩放回放](test_editor_workspace.py)。前两项分别支持 `--only menus`。工作台回放的 `--only controls` 与 `--only plugins` 可独立运行。

| 目标 | 验收依据 |
| --- | --- |
| 标题与保存 | 标题包含项目名、场景名和 Azure Studio。文档有修改时出现圆点。菜单保存与 Ctrl+Shift+S 均写入文档，圆点随之消失。 |
| 菜单 | 依次检查文件、编辑、资源、物体、组件、工具、窗口和帮助。一级菜单从窗口左缘起排。检查组件附加与撤销、渲染工作台、构建与发布、快捷键总览及双语切换。 |
| 默认布局 | 仅场景、层级、属性、资源浏览器、控制台五个面板组成四个区域。底部两个面板共用停靠区，资源浏览器先显示。1920×1080、100% 缩放下，场景画面本身至少占客户区的 60%。 |
| 播放与搜索 | 工具栏居中误差不超过 2 像素。运行切换为停止，暂停后单步推进一次。下拉菜单可模拟。Ctrl+K 与右侧搜索按钮均能打开命令面板。 |
| 控制台 | 制造可恢复的命令错误，核对级别、单行摘要及警告和错误总数。分别点击状态栏左侧、中央、右侧。关闭控制台后再点击，检查恢复、选中与输入焦点。 |
| 包工具 | 工具分组与测试项目清单、会话启用包一致。打开注册工具后切换到不使用插件的项目，核对旧工具和面板已移除。 |

## 复验方式

从引擎根目录经调度队列逐项执行。每个任务指定自己的运行目录与输出目录。以下为调度命令的参数示例，`$run` 为已登记的运行目录名，`$exe` 为待测 Release 程序的绝对路径。

```powershell
python -B D:/Projects/FYP-coordination/tools/dispatch.py run --owner studio-gui --task studio-window --kind gpu --run $run --estimate 100 --timeout 145 --command python -B tests/python/test_studio_gui.py --executable $exe --output "build/runs/$run/studio-window"
```

成功后，输出目录的 `latest.json` 指向本次回放，分项文件夹包含截图和 `evidence.json`。报告中的视口面积按场景图像的宽高乘积除以客户区面积计算，停靠区面积单独记录。高缩放与小尺寸另行核对内容可读性、手柄投影与鼠标命中。回放覆盖软件事件处理，实体键鼠和其他硬件需另行验证。
