# 雨线以南

《雨线以南》是一篇关于停用电台、失踪灯塔和旧呼号的互动短篇。项目中心选择“雨线以南”可以创建独立副本。轻量的[车站示例](../visual-novel/README.md)保留静态按钮、调查热区和场景交接。

## 工程入口

| 文件 | 用途 |
| --- | --- |
| `project.azureproject` | 资产挂载、启动关卡和输入映射 |
| `assets/lookout.azurelevel` | 电台场景、窗口设置、音源和导演 |
| `assets/lookout.azure2d` | 1920 × 1080 舞台、光源、立绘和天气 |
| `assets/story.azlualibs` | 引擎脚本库与剧情数据的依赖清单 |
| `assets/story.azluadata` | 角色、公共演出预设、鉴赏和玩家配置 |
| `assets/chapters/night.azluadata` | 第一章的场景目录、对白和六个回答 |
| `assets/chapters/answering.azluadata` | 第二章的分支回应与日出结尾 |
| `assets/en.azluadata` | 按节点、角色、选项和页面控件标识组织的英文表 |
| `assets/intro.mp4` | 由引擎渲染的九秒标题短片，1280 × 720，24 帧每秒，含原创器乐音轨 |
| `assets/dialog.rml` | 各页面的布局、控件模板与输入动作 |

章节的加载、维护与迁移见[分章节工程](../../docs/runtime/story-chapters.md)。编辑器内打开 Story Writing，选择章节下的对白节点即可改写。修改演出时可用时间轴定位，保存后从项目试玩进入标题页。

[检查剧本](../../docs/runtime/story-checks.md)可从诊断跳到对应章节。
在[剧本变量](../../docs/runtime/story-variables.md)查找 `signals`，可定位到呼号累加和插值显示处。
在[编辑选项](../../docs/runtime/story-choices.md)修改回答、去向、条件和赋值。
在[界面布局](../../docs/runtime/story-layout.md)调整对话框、立绘、选项与存读按钮。
在[时间轴](../../docs/runtime/visual-novel.md#story-timeline)编辑配音的起点和终点。
选择 `Export strings` 导出角色、对白、选项与页面文案。
在[分章翻译](../../docs/runtime/visual-novel-player.md#导出与更新译文)选择 `English`，可带回已有译文并核对新增的行。

发布独立游戏时按[游戏发布流程](../../docs/runtime/game-publishing.md)选择此工程。玩家操作见[游戏说明](GAME-GUIDE.md)，页面接入和存档格式见[玩家界面和阅读进度](../../docs/runtime/visual-novel-player.md)。

背景和人物为本项目生成的原创插画。`bearing.wav` 为本项目生成的原创器乐片段。工程仅引用运行时素材。

## 验证

[Player 回放](tests/check_player.py)接受 Release Player 路径与新的受管输出目录。`read` 从空资料开始，`continue` 以同一个 `--profile` 目录重新启动并选择第六个回答。独立的 `display` 使用 960 × 540 初始窗口，核对交换链重建后的截图尺寸。使用 `--package` 指向独立发行目录时，从发行清单解析可执行文件、资源根和工程。

[手动槽冲突回放](tests/check_save_conflicts.py)在独立 Player 中点击存档卡片。
使用 `check_player.py` 的 `--route conflicts`，指定 `--profile` 和新的输出目录。
可用 `--package` 指定已解压的独立包。
来源档案应已依次完成 `read` 和 `continue`。
回放只在新目录模拟写入，核对保护提示、重新选择、确认覆盖和缩略图。

## 立绘与演出素材

林澈的半身构图使用 1024 × 1536 立绘。基础层、嘴部和眼部共享画布、法线、材质、景深、视差和形变参数。嘴部有闭合、轻声、重音三种状态，眼部独立眨眼。法线贴图按面部、外套褶皱、衣领和袖子曲面绘制，材质贴图的三个通道控制漫反射、轮廓光和自发光。

林澈的五句英文配音分别使用 `call.wav`、`code.wav`、`home.wav`、`wind.wav`、`lamp.wav`。五个声源的 `meter` 均开启。静音段保持闭口。

旁白逐字音效使用单独的 `tick.wav`。以上声音为本项目生成，按句切分并调整了响度。

`call` 示范注音、变色、加粗和停顿，`charts` 示范局部震动，`answer` 按 `{signals}` 插入当前读数。六个回答使用独立的翻译键。读完 `close` 后可在鉴赏室检查日出插画和结尾场景。

`locale` 从空目录开始，使用英文回答、中文回顾和跨语言快读。`locale-resume` 使用相同存档目录再次启动，切回中文并走到日出。`movie` 检查播放、暂停、继续、跳过和自然结束。

`long` 仅在全新测试副本内扩展两章的支线，验证超过 4 MiB 的真实文本、跨章回退和千条以上的全局已读。附加正文与预置已读只存在于运行目录。

`gallery` 完成一次正式剧情后，回看“来自海上的呼号”和“归航”。
场景包含暂停、上一句、下一句、重播和白闪转场。
回放项目用 `sequence` 列出播放顺序，剧情进度独立保留。

`clips` 在工程副本内检查同源配音、静音区间和逐行重听。
`layout` 导入由编辑器生成的样式文件，核对控件坐标与立绘位置。
工程创建、演出和玩家操作的结果见[验收索引](../../docs/acceptance/visual-novel/README.md)。

`choices` 仅在测试副本将回答数扩展到 512。
点击末行后，条件筛选保留第 257 至 511 项。
切换语言再点击第 255 行，目标仍是原始第 511 项。
连续回退两次后应立即恢复全部回答。

`upgrade` 用 `--profile` 指定前一版按 `read` 和 `continue` 顺序运行后的档案目录。
测试把七份档案复制到新的受管输出目录，用当前版加载并另存。
比较变量、节点、前序对话、转场时间和缩略图后，核对来源文件摘要。
跨语言回退和多选项用例见[阅读进度验收](../../docs/acceptance/visual-novel/2026-12-29-reading.md)。
当前游戏、编辑器与旧版档案核验见[手动存档保护与发行验收](../../docs/acceptance/visual-novel/2026-12-29-protected-saves.md)。
