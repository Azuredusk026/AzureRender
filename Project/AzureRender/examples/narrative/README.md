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

## 同场景商店

把 `startupScene` 设为 `assets:/shop.azurelevel` 并启动。
[指令表](assets/shop-commands.azluadata)声明准备、交易与收据三条指令。
[玩法表](assets/shop-gameplay.azluadata)将它们绑定到商店与收据信号。
[剧情表](assets/shop.azluadata)只包含分支、条件和短台词。

1. 点 `Next` 打开商店。点 `Select` 选中物品。
2. 点 `Save` 存档，点 `Leave` 返回拒绝分支，再点 `Load` 恢复。
3. 在商店点 `Signal` 插入一段剧情。此时也可保存并重开后读档。
4. 点 `Next` 返回挂起的交易。点 `Buy` 支付两枚币。
5. 余额变为三枚。剧情只在已持有且余额达到三枚时显示 `Use`。
6. 点 `Use` 消耗物品，点 `Next` 结束。点 `Signal` 可以再次触发剧情。

游戏视口有键盘焦点时，按 S 存档，按 L 恢复。
`merchant.lua` 用 `self:find("director")` 查找服务的接收者。
`managed/Merchant.cs` 与 `managed/Director.cs` 使用同一服务协议。
[运行系统](../../docs/architecture/narrative-runtime.md)列出通道与参数。
待办状态以 `progress` 存入导演，读档后由 `poll` 取回新票据。

在引擎目录运行 `tools/test_narrative_gameplay.py`。
`--binary` 指向 Release Player，`--output` 指向新的受管诊断目录。
`--backend lua` 验证默认工程。`--backend coreclr` 使用 .NET 9 SDK。
后者在测试副本中编译示例脚本并替换两份脚本绑定。

`--artifacts` 可指定与 Player 匹配的 CoreCLR 引擎绑定目录。
`--dotnet` 可指定 SDK 可执行文件。每次回放使用独立存档根目录。
