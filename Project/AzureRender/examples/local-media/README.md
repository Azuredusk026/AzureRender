# 本地媒体工作间

本示例使用公共 Player、脚本接口和项目媒体服务。
音乐与图片通过原生对话框导入。
已提交副本保存在指定项目档案内。
界面使用 1280×720 像素工作区。

## 生成与启动

在引擎根目录执行命令。
将 `$player` 指向已安装的 `AzurePlayer.exe`。
将 `$resources` 指向同版本安装资源根目录。
资源目录包含编译着色器、默认字体及中文回退字体。

```powershell
$mediaRun = python -B tools/artifact_cleanup.py --new-run local-media-example --planned-bytes 16777216
python -B tools/cli/assets/build_local_media_example.py --output "$mediaRun/workspace"
& $player --project "$mediaRun/workspace/project.azureproject" --save-root "$mediaRun/profile" --resource-root $resources --width 1280 --height 720
python -B tools/artifact_cleanup.py --finish $mediaRun
```

输出工程目录须由本次生成独占。
项目身份保持固定，同一档案根目录可恢复已导入条目。
`--save-root` 为本次运行提供持久项目档案。
产物保留按[项目产物规则](../../docs/development/artifact-retention.md)执行。

## 操作

音乐区支持文件多选和文件夹递归导入。
支持格式为 WAV、MP3、FLAC、OGG 和 M4A。
上一首、播放、暂停及下一首使用同一音频组件。
曲目结束后按列表继续播放。

图片区支持 PNG、JPG 和 JPEG。
同一内容复用条目，上下张切换保留当前选择。
源文件搬移后，项目继续使用已导入副本。
缺失缓存可通过重新导入源文件恢复。

取消操作保留已经完成的导入。
损坏文件记录失败，其余合法文件继续处理。
列表、失败状态和重开使用[运行时媒体契约](../../docs/runtime/local-media-service.md)。
保存失败时，控制器保留待写入的媒体偏好。
正常关闭时再次保存，重开后恢复选择。
高版本档案保留原字节。主线四次 Player 回放覆盖这三种情况。
[主线回执](../../docs/acceptance/npr-room/evidence/2026-11-25/main-media-exit/verification.json)

实体操作和听感按[人工复验登记](../../docs/acceptance/npr-room/manual-retest.md)记录。

[活动导入检查](../../docs/acceptance/npr-room/platform-scenarios.md#活动媒体导入的取消与退出)覆盖取消与正常退出。
自动回放确认暂存释放、源文件完整及重开后的导入能力。

## 独立目录包

使用 [Windows 发布工具](../../docs/runtime/game-publishing.md)生成目录包。
将整个目录移动至目标位置，运行命名入口或命令脚本。
两个入口共用项目身份、启动参数及档案定位规则。
开发验收通过环境变量或参数指定 D 盘档案。

[目录包证据](../../docs/acceptance/npr-room/platform-scenarios.md#原创媒体独立目录包)记录搬移后的三个实际进程。
自动检查覆盖选择、播放、图片、重开及退出释放。
实体操作和听感保持待人工复验。
