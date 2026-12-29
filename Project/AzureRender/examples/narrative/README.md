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

## 同图双舞台

工程中有两种场景绑定，均使用 `assets/shared.azluadata`。
在 `project.azureproject` 的 `startupScene` 选择一个场景，再重开工程。
运行场景后点两次 `Next`。也可按空格前进，按 S 保存，按 L 恢复。

| 场景 | 舞台表 | 检查点 |
|---|---|---|
| `assets:/flat.azurelevel` | `flat.azluadata` | 矩形位移、缩放和画布机位 |
| `assets:/space.azurelevel` | `space.azluadata` | 方块变换、机位切换与动画触发 |

`actions.azluadata` 声明三个舞台指令。
`close` 节点在起点设置姿态，0.1 秒切换镜头，0.25 秒启动动作。
两种绑定共用 `dialog.rml` 的台词和前进按钮。
[舞台契约](../../docs/architecture/narrative-stages.md)说明映射与采样单位。

`plugins` 决定编辑器工作区。
`runtime.systems` 的 `narrative` 项指定运行时导演节点。
玩家实例可直接从启动场景加载绑定。
运行入口在 `engine:/assets_public/narrative/director.lua`。
