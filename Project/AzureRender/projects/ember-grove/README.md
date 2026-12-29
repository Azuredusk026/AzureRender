# 暮林小熊猫

暮林小熊猫是 AzureRender 的网格短绒示例。头、身体和环尾是三个独立的 Blender 生长面。眼睛、口鼻、漆台和远景由普通网格组成。脚本负责镜头和表情，毛根、风场、弯曲、着色和透明合成由原生渲染特性处理。

## 试玩

在 Windows 试玩目录中双击 `暮林小熊猫.exe`。按 `P` 播放一次 24 秒演示，按 `R` 复位。拖动毛发抚摸，拖动空白处环绕，滚轮缩放。更多操作见[按键与视角](GAME-GUIDE.md)。

首次启动需要创建本机管线缓存。在本次测试的 RTX 4060 Laptop GPU 上，两次空缓存启动从首条工程日志到渲染初始化结束约需 32 秒。请等待画面出现，保留试玩目录中的本机缓存可供下次启动使用。

高刷新率屏幕可使用对照页同目录的 `HighRefresh.cmd`。只解压了试玩 ZIP 时，在试玩目录执行 `.\start-game.cmd --set runtime.maxFrameRate=120`。该选项仅修改当前进程的上限，实际帧率取决于渲染负载和显示设备。

从 AzureRender 目录使用 Release 版 Player 启动完整项目。

```powershell
.\build\ninja-msvc-release\AzurePlayer.exe --project projects/ember-grove/project.azureproject --width 1920 --height 1080
```

按 `F` 检查眼眶和口鼻遮罩，按 `M` 观察耳尖，按 `T` 看尾环和毛簇。按 `2` 看几何轮廓，按 `3` 看物理引导丝，按 `4`、`5`、`6` 分别查看固有色、漫反射和毛流切线。按 `1` 回到最终着色，按 `X` 观察毛发从底模展开的过程。

## 制作与接入

[工程包说明](SourceGuide.md)介绍如何解压 `EmberGrove-Source.zip`、用试玩包的 AzurePlayer 打开源工程，以及把短绒接到另一件道具上。

| 文件 | 用途 |
| --- | --- |
| [ember.blend](authoring/ember.blend) | 编辑原始网格、毛色、毛长及梳向 |
| [制作说明](authoring/README.md) | 导出 GLB、校验顶点属性与文件摘要 |
| [grove.azurelevel](assets/grove.azurelevel) | 定义三个生长面、光照、镜头与毛发参数 |
| [studio.lua](assets/studio.lua) | 处理输入、角色动作、相机与单次演示 |
| [studio.rml](assets/studio.rml) | 定义界面及按钮绑定 |
| [毛发组件](../../docs/runtime/mesh-strands.md) | 设置容量、刚度、风、梳向和透射 |
| [视口指针](../../docs/runtime/viewport-pointer.md) | 在场景脚本中读取可用的指针和滚轮 |

工程预先生成 524,288 个固定毛根，默认提交一半。头、身体和尾巴分别由 1,440、640 和 480 条引导丝驱动。按 `G` 切换密度时保留同一组引导丝与毛根绑定。

毛发随部件整体变换，适用于短绒、饰物和刚性角色部件。蒙皮变形与长发多关节碰撞的限制见[适用范围](../../docs/runtime/mesh-strands.md)。

## 给普通道具加短绒

[独立样件](swatch.azureproject)使用同一渲染特性。它只有普通网格、灯光和相机，无需角色脚本。可先把 [swatch.azurelevel](assets/swatch.azurelevel) 中的样件资源换成自己的静态三角网格，保留 `groomMap: false`，按网格尺寸设置长度和直径。需要局部方向及花纹时按制作说明写入控制通道。

```powershell
.\build\ninja-msvc-release\AzurePlayer.exe --project projects/ember-grove/swatch.azureproject --width 1920 --height 1080
```

## 采集与复测

[场景检查](../../tests/strands/scene_contract.py)核对网格、材质通道、关卡与按键。分层采集固定镜头帧次。性能测试关闭截图，记录逐帧 CPU 工作时间和 GPU 时间。

视频录制预热后按 `P`，以每秒 60 帧的固定时间步运行。录制速度由编码和存储吞吐决定。

[复测说明](../../docs/acceptance/strands/2026-12-30-ember-grove.md)列出打包、采集、测量和视频核验的命令。生成对照页后，打开 `dist/ember-grove/index.html`。选择脸颊、全景或耳尖，拖动分隔线。双击放大，移动鼠标检查局部。

点击「全屏」或「大图」可放大对照。浏览器限制全屏时，画面会在窗口内放大。按 `Esc` 返回。

展开「比较抚摸回弹与持续阵风」，切换按住时与松手后的同帧原图。展开「放大检查耳缘与抗锯齿」，对照单帧、时序重建与超采样参照。
