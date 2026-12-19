# AzureRender 实机画面

[引擎总览](https://azuredusk.work/projects/azurerender)展示从编辑器进入游戏的过程。[制作记录](https://azuredusk.work/blog/azurerender-workflow)记录了用同一条输入检查角色移动的方法。

![Manny 站在 Sky Steps 的起点](../docs/media/platformer-course.webp)

起点正前方是第一枚金币。沿主路跳过七处间隔，可以捡到八枚金币。另两枚放在支路上。走进蓝色终点门就能通关。

## 画面索引

| 场景 | 观察重点 |
| --- | --- |
| [编辑器](images/editor/editor_workspace_1920x1080.png) | 选中主角，查看变换、碰撞轮廓和资源列表 |
| [探索关](images/gameplay/exploration_1920x1080.png) | 白色主角与蓝色向导的位置，以及左上角的任务提示 |
| [庭院](images/gameplay/courtyard_1920x1080.png) | 跟随镜头、台阶和近墙空间 |
| [游乐场](images/gameplay/workshop_1920x1080.png) · [侧面步态](images/gameplay/manny_walk_side_1920x1080.png) | 台阶高度、手脚摆动与脚底落点 |
| [装卸区](images/gameplay/loading_bay_1920x1080.png) | 绕过立柱、推箱和站定转身 |
| [终末地全身](images/character/character_endfield_public_fullbody_v1_1280x720.png) · [近景](images/character/character_endfield_public_closeup_v1_1280x720.png) | 角色材质和面部光影 |
| [黑洞](images/blackhole/blackhole_temporal_beauty_v1_1280x720.png) | 吸积盘与引力透镜 |

## 采集与复核

教程图使用无损 WebP。清单中的 `sourcePngSha256` 对应原始帧，`rgbaSha256` 对应解码后按行排列的 8 位 RGBA 像素。

Sky Steps 起点的第 2 帧可以用来核对游戏包。开发版、独立游戏包、移到含中文和空格的目录后的游戏包，以及本机交付版输出了逐字节相同的 PNG。四次截图的 SHA-256 都以 `679ad625d9623739` 开头。

两次回放都从探索关出发，使用同一份键盘输入。第 1,337 帧要等新关卡接管输入。开发版多等了 30 帧，交付版多等了 60 帧。

等待时长取决于当次加载进度。两次都走完了 2,758 帧的路线，在 Sky Steps 捡到八枚金币并通过终点门。

重新生成两关后，我又用相同的输入跑了一遍。这次切关等了 28 帧，同样能到终点。独立游戏包也通过了 620 帧的跳跃、跌落、重生和重开检查。

采集记录的 `verification.requiredImports` 保存了这轮复测结果。三个源工程在缺少导入目录时会报告错误。无 UE 的测试环境用独立的参考工程完成校验。

编辑器和第三人称场景使用 RTX 4060 Laptop，以 1920 × 1080 采集。角色来自 Epic Games 的 [UE5 第三人称模板](https://dev.epicgames.com/documentation/zh-cn/unreal-engine/third-person-template-in-unreal-engine)。此目录仅保存公开展示的画面和采集记录。模型、纹理与动画源文件保留在本机。

[图片清单](portfolio_manifest.json)记录每张图片的尺寸和 SHA-256。[Manny 采集记录](evidence/gameplay/manny.json)包含本机导入版本、播放器和关卡摘要、回放输入、选帧序号与通关结果。序号从零开始。

`sourceHash` 为采集时导入工具各文件路径与摘要按路径排序、编码为紧凑 JSON 后的 SHA-256。每个场景另记当次可执行文件的摘要。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/verify_portfolio.ps1
```

[资源导入与回放](../projects/Core3CShowcase/README.md) · [从空关卡制作游戏](../docs/tutorials/editor-first-game.md) · [渲染架构](../docs/architecture.md) · [早期验收](../docs/acceptance/p2/2026-10-05.md)
