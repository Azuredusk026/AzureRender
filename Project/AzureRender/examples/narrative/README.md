# 叙事插件最小工程

在项目中心选择「互动叙事」可创建带独立标识的工程副本。
[操作说明](GAME-GUIDE.md)随新工程复制。默认场景使用两行台词和三块矩形。

[指令编辑工程](project.azureproject)用于从两行台词开始搭图。
[同场景商店](shop.azureproject)可以直接试玩挂起、回传、存读档和信号中断。
两份清单共用资源目录，各有独立的工程标识。

在指令编辑工程的 `Story Writing` 中选择 `start` 或 `end` 检查两张图卡。
场景使用三块纯色矩形。台词来自[剧情表](assets/graph.azluadata)，控件来自[界面文件](assets/dialog.rml)。

工程通过 `plugins` 选择 `narrative`。
复制工程并将副本的清单设为 `[]`，可对照通用场景编辑器。
对照时保持原件与副本的场景、界面和剧情数据一致。
[插件契约](../../docs/architecture/editor-plugins.md)说明注册和释放顺序。

[首单优惠教程](../../docs/tutorials/narrative-project.md)演示从添加声明到同场景试玩的完整操作。

## 项目指令

[声明表](assets/commands.azluadata)提供三种项目指令。
初始剧情从 `start` 直接到 `end`。按以下步骤插入物品、小游戏与计时指令。

1. 在 `Writing` 选中 `start`，点 `+ Command`，选择 `Give item / GiveItem`。
   在 `Item` 选择 `key`，保持数量为 1，点 `Apply`。
2. 选中新图卡，点 `+ Command`，选择 `Mini game / PlayMinigame`。
   `win` 和 `leave` 最初都指向 `end`。
   在 `Branches` 把 `leave` 改为该小游戏自己的 `retry` 输入。
3. 搜索并选中 `start`，切到 `Story Timeline`。
   点 `Stat change` 旁的加号，拖动菱形键到 0.4 秒附近。
   用 `Edit key` 检查 `score` 的改变量为 1.5。每页最多显示六条轨道。
4. 切回 `Writing`，点 `Play story`。首句的时间键到达时，`Score` 增加 1.5。
   编辑预览只采样画面，玩法回调由运行实例执行。
5. 点 `Next` 后 `Key` 变为 1。点一次 `Hit`，再点 `Leave`。
   交互从 `retry` 入口重启，物品数量保持不变。
6. 点两次 `Hit`，通过 `win` 出口前进到末句，`points` 变为 2。

[玩法声明](assets/board-gameplay.azluadata)限定脚本能读写的字段。
[玩法脚本](assets/board.lua)按处理器名注册三个回调。
复制指令声明时，可以沿用同一处理器与参数约定。
新处理器须在玩法声明和项目回调中注册。
详见[指令契约](../../docs/architecture/narrative-commands.md)。

## 原版分层剧本

选择 `assets:/legacy.azurelevel` 运行两句台词的分层剧本。
该场景使用原有的剧情库、预设和视觉小说导演。
在首句点 `Save`，点 `Next` 后变量 `visits` 变为 1。
点 `Load` 后回到首句，变量恢复为 0。
可在编辑器中更改台词、检查旧版轨道和撤销修改。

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

### 双文档预览

在资源浏览器依次打开 `flat.azurelevel` 和 `space.azurelevel`。
两个文档使用同一份剧本，在各自时间轴上选择 `close`。
将二维游标停在 0.5 秒，将三维游标停在 0.75 秒。
在二维时间轴把 `Play` 键移到 0.9 秒。
切回三维文档，自动重载后方块应回到动作前的位置。
回到二维文档撤销，三维文档重载后恢复原位。
两个文档分别保留自己的机位与游标。

### 跨舞台读档

1. 在二维场景进入 `Close`，等方块移动完后点 `Save`，退出 Player。
2. 只把 `startupScene` 改成 `assets:/space.azurelevel`。
   重新启动后点 `Load`，检查三维机位和方块动作，再次保存并退出。
3. 换回 `assets:/flat.azurelevel` 重新启动并读档，检查矩形位移和缩放。

三次启动保留同一个项目标识、导演名、图、指令表和存档目录。
快照记录剧情游标和本地时钟，各舞台按当前绑定重建画面。
[验证工具](../../tests/python/test_narrative_stages.py)的 `--host player --mode flat --exchange` 覆盖上述步骤。

`plugins` 决定编辑器工作区。
`runtime.systems` 的 `narrative` 项指定运行时导演节点。
玩家实例可直接从启动场景加载绑定。
运行入口在 `engine:/assets_public/narrative/director.lua`。

## 同场景商店

直接打开 [shop.azureproject](shop.azureproject)。也可以在引擎目录用 Release Player 启动。

```powershell
& ./build/ninja-msvc-release/AzurePlayer.exe --project ./examples/narrative/shop.azureproject
```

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
`merchant.lua` 和 `board.lua` 使用同一套 `NarrativeModule.bind` 回调接口。
[接入说明](../../docs/architecture/narrative-gameplay.md)列出更新顺序、权限和恢复要求。
`managed/Merchant.cs` 与 `managed/Director.cs` 使用同一服务协议。
C# 项目把 [GameplayModule.cs](../../managed/Narrative/GameplayModule.cs) 和
[GameplayFrame.cs](../../managed/Narrative/GameplayFrame.cs) 与自身的脚本一起编译。
[运行系统](../../docs/architecture/narrative-runtime.md)列出通道与参数。
待办状态以 `progress` 存入导演，读档后由 `poll` 取回新票据。

在引擎目录运行 `tests/python/test_narrative_gameplay.py`。
`--binary` 指向 Release Player，`--output` 指向新的受管诊断目录。
`--backend lua` 验证默认工程。`--backend coreclr` 使用 .NET 9 SDK。
后者在测试副本中编译示例脚本并替换两份脚本绑定。

`--artifacts` 可指定与 Player 匹配的 CoreCLR 引擎绑定目录。
`--dotnet` 可指定 SDK 可执行文件。每次回放使用独立存档根目录。
也可用 `--resume-backend` 为最后一次启动选择另一套运行时。
只要有一个阶段使用 `coreclr`，就需要 SDK 和引擎绑定。
反向复测时，用 `--compare` 指向前一次回放的 `gameplay.json`。
工具检查同一 Player、同一组数据表、档名、存档内容与画面摘要。
仅运行中台词的时钟可以不同，挂起帧的时钟必须为零。
