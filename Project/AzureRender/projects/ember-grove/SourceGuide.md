# 暮林小熊猫工程包

完整解压 `EmberGrove-Source.zip`。工程包内含 Blender 模型、AzureRender 关卡、脚本和网格，不含引擎。运行时使用支持 `mesh.strands` 与 `viewport-pointer` 的 AzureRender 版本。

## 打开工程

用 AzureRender 打开 [project.azureproject](project.azureproject) 查看可互动角色。按 `P` 观看连续镜头，按 `G` 切换密度，按 `M` 查看耳尖。其余操作见[按键说明](GAME-GUIDE.md)。

也可以在 Windows 试玩包的 `bin` 目录使用 AzurePlayer。把下列路径替换为解压后的文件路径。

```powershell
.\AzurePlayer.exe --project "D:\Games\ember-grove\project.azureproject" --width 1920 --height 1080
```

## 在游戏里试自己的模型

1. 打开 [swatch.azureproject](swatch.azureproject)。这是只含静态道具、灯光和相机的样件。
2. 在自己的项目中导入三角网格。参考 [swatch.azurelevel](assets/swatch.azurelevel) 的 `renderSettings` 启用 `mesh.strands`，使用 `character` 管线和单采样深度。
3. 给模型节点添加样件中的 `azure.mesh-strands` 组件。保留 `groomMap: false`，让毛发沿法线生长。调整 `length`、`diameter`、`tint`，逐步增加 `density`。
4. 为可动刚性部件分别建立生长面。角色示例在头、身体和尾巴三个节点上添加组件。骨骼蒙皮和形态键不在当前支持范围。

[原始模型](authoring/ember.blend)可以用 Blender 5.1.2 打开。[制作说明](authoring/README.md)给出毛色、长度与梳向的属性约定以及导出和校验命令。[控制脚本](assets/studio.lua)展示如何从场景指针更新画笔位置和压力。
