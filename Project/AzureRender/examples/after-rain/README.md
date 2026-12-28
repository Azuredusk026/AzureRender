# 雨线以南

《雨线以南》是一篇关于停用电台、失踪灯塔和旧呼号的互动短篇。项目中心选择“雨线以南”可以创建独立副本。轻量的[车站示例](../visual-novel/README.md)保留静态按钮、调查热区和场景交接。

## 工程入口

| 文件 | 用途 |
| --- | --- |
| `project.azureproject` | 资产挂载、启动关卡和输入映射 |
| `assets/lookout.azurelevel` | 电台场景、窗口设置、音源和导演 |
| `assets/lookout.azure2d` | 1920 × 1080 舞台、光源、立绘和天气 |
| `assets/story.azlualibs` | 引擎脚本库与剧情数据的依赖清单 |
| `assets/story.azluadata` | 章节、角色、演出、分支、鉴赏和玩家配置 |
| `assets/dialog.rml` | 各页面的布局、控件模板与输入动作 |

编辑器内打开 Story Writing，选择章节下的对白节点即可改写。修改演出时可用时间轴定位，保存后从项目试玩进入标题页。发布独立游戏时按[游戏发布流程](../../docs/runtime/game-publishing.md)选择此工程。玩家操作见[游戏说明](GAME-GUIDE.md)，页面接入和存档格式见[玩家界面和阅读进度](../../docs/runtime/visual-novel-player.md)。

背景和人物为本项目生成的原创插画。`bearing.wav` 为本项目生成的原创器乐片段。工程仅引用运行时素材。

## 验证

[Player 回放](tests/check_player.py)接受 Release Player 路径与新的受管输出目录。`read` 从空资料开始，`continue` 以同一个 `--profile` 目录重新启动并选择第六个回答。独立的 `display` 使用 960 × 540 初始窗口，核对交换链重建后的截图尺寸。使用 `--package` 指向独立发行目录时，从发行清单解析可执行文件、资源根和工程。

## 立绘与演出素材

林澈的半身构图使用 1024 × 1536 立绘。基础层、嘴部和眼部共享画布、法线、材质、景深、视差和形变参数。嘴部有闭合、轻声、重音三种状态，眼部独立眨眼。法线贴图按面部、外套褶皱、衣领和袖子曲面绘制，材质贴图的三个通道控制漫反射、轮廓光和自发光。

林澈的五句英文配音分别使用 `call.wav`、`code.wav`、`home.wav`、`wind.wav`、`lamp.wav`。五个声源的 `meter` 均开启。静音段保持闭口。旁白逐字音效使用单独的 `tick.wav`。以上声音为本项目生成，按句切分并调整了响度。
