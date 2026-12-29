# 叙事插件最小工程

用编辑器打开 [工程文件](project.azureproject)。
在 `Story Writing` 中选择 `start` 或 `end` 检查两张图卡。
场景使用三块纯色矩形。所有文本都在[剧情表](assets/graph.azluadata)中。

工程通过 `plugins` 选择 `narrative`。
复制工程并将副本的清单设为 `[]`，可对照通用场景编辑器。
两份工程使用相同的场景、界面与剧情数据。
[插件契约](../../docs/architecture/editor-plugins.md)说明注册和释放顺序。

## 项目指令

[声明表](assets/commands.azluadata)提供三种项目指令。
在剧情图选中 `start`，点击 `+ Command`。
选择 `GiveItem`，设置枚举和数量，再点击 `Apply`。
点击 `PlayMinigame` 图卡可编辑两条分支的目标输入。

时间轴在每页显示最多六条轨道。
在台词上选择 `Stat change` 旁的加号。
拖动菱形键调整时间，用 `Edit key` 编辑参数。
编辑预览只采样画面。玩法回调由运行实例执行。
详见[指令契约](../../docs/architecture/narrative-commands.md)。
