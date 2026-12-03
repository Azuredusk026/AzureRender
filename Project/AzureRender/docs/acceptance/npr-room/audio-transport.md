# 音源播放控制

> 状态为 P3 局部验收。原版音乐的流式播放、暂停、调音量和切曲通过独立 Windows Player 回放。

Lua 和托管脚本使用同一音源控制接口。暂停保留采样位置，恢复沿该位置继续。调整 `azure.audio-source` 的音量字段只更新增益。单独暂停的音源在全局恢复后保持暂停。显式播放从音源开头开始。

短音效使用预解码采样，长音频使用流式解码。两种音源均使用原子采样位置供主线程读取。离线混音用例验证短音效暂停时保持静音，恢复时有输出，调零音量时播放次数和混音能量保持稳定，并验证循环回绕与单次播放的结束位置。

## 音源增益淡化

房间音乐的增益淡化时长为 200 毫秒。
离线混音使用两首项目自有音源验证改向、暂停、换源和循环。
音源组件通过序列化重开核对淡化时长。
[短检收据](evidence/2026-12-03/room-audio-gain-l1.json)

## 房间音乐双分辨率回放

独立 Player 使用正式房间界面和两首项目自有音源。
960×540 核对静音、调音改向、暂停和换源。
1280×720 使用同一存档冷重开，核对偏好恢复与单曲循环。
淡化曲线沿用离线混音证据。[集成收据](evidence/2026-12-03/room-audio-gain-l2.json)

从引擎根目录调用以下命令，使用包含增益淡化契约的 Player。

```powershell
python -B tools/npr_room/test_audio_gain.py --player $player --project examples/npr-room/project.azureproject --resource-root $resources --output $replay
```

## 统一房间三档音频回放

1280×720 核对音乐偏好恢复与单曲循环。
1280×800 保存音乐音量和循环环境声偏好。
1920×1080 从同一档案冷开，核对暂停状态和环境声播放。
两档补验记录物理客户区与帧缓冲尺寸。[三档收据](evidence/2026-12-03/room-audio-layouts-l1.json)

从引擎根目录调用冷重开入口。
`$priorReplay` 指向已留存的房间回放目录，其中含工程和存档。

```powershell
python -B tools/npr_room/test_audio_gain.py --player $player --cold-room-from $priorReplay --resource-root $resources --output $replay
```

## 正式房间音乐与计时提示音

### 三档音频和章节提示

使用同一档案依次启动 1280×720、1280×800 和 1920×1080 的独立 Player。
正式目录解析出两首可播放的自有音乐，每档均起播、换轨并核对暂停游标。
三个窗口分别使用 A、B、C 组起止提示音，并播放共用的暂停提示音。
两次冷开核对音乐和计时音偏好，并从章节日志打开原创分支提示。
[三档回放收据](evidence/2026-12-04/room-three-audio-profile-l2.json)

```powershell
python -B tools/npr_room/test_audio_gain.py --live-three-audio --player $player --project examples/npr-room/project.azureproject --resource-root $resources --output $replay --warm-cache $warmCache
```

### 音量与计时恢复

Player 从正式房间描述符启动，使用独立测试档案。
在三档窗口冷开后，通过 RmlUi 操作音乐音量和正计时。
每档恢复上轮音乐偏好和一秒计时检查点。
计时开始和暂停各播放一次提示音。[实景收据](evidence/2026-12-04/room-live-audio-l2.json)

从引擎根目录调用正式房间入口。

```powershell
python -B tools/npr_room/test_audio_gain.py --live-room --player $player --project examples/npr-room/project.azureproject --resource-root $resources --output $replay
```

## 房间音乐双源换轨

`room_music_crossfade_sources` 将每首曲目的标识绑定到独立音源实体。
各实体配置与曲目对应的资源、零初始增益和 200 毫秒淡化时长。
切换时先起播目标音源，成功后再交换两路增益。
返回仍在播放的音源时沿用其游标。切换目标起播失败时保留当前曲目与增益。

淡出的音源以静音播放至曲目结束。暂停冻结两路游标，场景卸载释放音源。
回放在受管工程副本中操作现有音乐面板，核对双路重叠、反向、计时提示和冷重开。
窗体回放记录两路播放状态、目标增益和游标。[双源回放收据](evidence/2026-12-04/room-live-crossfade-l2.json)
混音采样见[离线收据](evidence/2026-12-03/room-audio-crossfade-l1.json)。
使用安装布局时，可传入 `--warm-cache` 为受管工程副本预热 Vulkan 缓存。

```powershell
python -B tools/npr_room/test_audio_gain.py --live-crossfade --player $player --project examples/npr-room/project.azureproject --resource-root $resources --output $replay
```

## 独立 Player 回放

共享队列任务 1696 使用 Recovery 的 Aqua Room 和 ChilDream。Player 启动两次流式音源，第一首暂停在约 0.06 秒，暂停期间将音量从 50% 调为 25%。恢复后采样位置前进至约 0.09 秒，再停止并替换为第二首。退出释放所有缓冲区与图像。

任务 1697 使用同一 Player 完成 850 帧启动与房间回归，消费 23 个事件，触发五次原版提示音，角色动作序列为 `[0, 1, 0]`。

| 证据 | SHA-256 |
| --- | --- |
| 流式回放报告 | `7b55eefd91acac2f8bbe1a30a8658e34b26910ef2966050010318dd675d1dbd6` |
| 房间回归报告 | `94a257468c798f2fbc827f3105ba40e8c95ed483275333c534eb32ac37fc3ebc` |
| Release Player | `1a873a9d31a5dbd23107cd8158499b9031c5a306f56761b39dcba8db40a71933` |

## 复验

```powershell
& $presentationTests $publicGameplayProject
python -B tools/npr_room/test_audio_transport_player.py --player $player --source $unitySource --resource-root $resources --output $transportReplay
python -B tools/npr_room/test_room_startup_player.py --player $player --project $progressionProject --resource-root $resources --output $roomReplay --expect-heroine
```
