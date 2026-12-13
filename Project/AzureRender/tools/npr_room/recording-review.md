# 本机录制素材核验

[重压工具](repack_recording.py)处理已有授权的本机成片。输入应含一条视频和一条音轨。工具读取录制收据和独立的工程验收收据，在新目录中生成 `review.mp4` 与 `receipt.json`。正式入口、存档和原片由发布流程保管。

## 录制来源

两份收据采用 UTF-8 编码的 JSON 对象。摘要使用小写十六进制 SHA-256。录制收据对应最终交付的输入文件和录制时的工程，验收收据来自实机交互与动作回归。工程清单应覆盖全部变更项，包括沿用的材质及道具绑定。多段剪辑应先逐段核实同一版本，再计算合成输入的摘要。

| 字段 | 对应文件 | 所需收据 |
| --- | --- | --- |
| `sourceSHA256` | 送交重压的本机录制文件 | 录制 |
| `playerSHA256` | 实际运行的播放器 | 录制、验收 |
| `projectLockSHA256` | 工程的 `.project-lock.json` | 录制、验收 |
| `levelSHA256` | 实际载入的关卡文件 | 录制、验收 |

摘要可以验证文件一致性。素材许可、采集时间以及剪辑中每段画面的实际来源需结合采集命令和原始记录核实。

## 操作

从引擎目录运行，`$source` 指向本机录制文件，`$capture` 和 `$release` 分别为录制和验收收据，`$review` 为已取得空间预算的任务下的新目录。

```powershell
$python = 'build/reinstall-environment/venv/Scripts/python.exe'
& $python -B -m tools.npr_room.repack_recording $source $capture $release $review
```

工具使用项目虚拟环境中的 FFmpeg 对源片与输出片的第一条视频和音轨执行完整解码，并用 OpenCV 核对容器帧数、画幅与帧率。视频编码为 H.264，像素格式为 `yuv420p`，音频编码为 AAC。默认保留源片时序。帧率、帧数、分辨率或来源不一致时终止并清理暂存目录。源片及输出片的完整解码各限时 120 秒，重压限时 150 秒。

入选前核对交付规格、操作画面和声音同步。发布时留存原片、报告、入口和两套版本摘要，核实回退副本后再更新正式文件。媒体与收据留在本机。

## 回归

```powershell
& $python -B -m unittest tools.npr_room.test_repack_recording tools.npr_room.test_launch_room_bundle
```

[测试](test_repack_recording.py)使用临时生成的标准色条和测试音，覆盖来源错配、收据缺项、文件变更、完整解码、计数异常、失败清理及已有输出保护。
