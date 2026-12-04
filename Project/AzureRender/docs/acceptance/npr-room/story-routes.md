# 剧情命令与跳转

> 源表记录剧情分支。Player 覆盖按剧情组和实际入口登记。

Recovery `CommandType` 为剧情主表实际使用的 44 种命令提供名称。报告保留原表行号、剧情组、选项连续区间及跳转目标。

`ScenarioReader.SelectionJump` 按当前剧情组内的源表顺序查找第一个目标。报告保留其行号和同组同名行。普通选项与教学选项使用各自的连续区间，教学选项同时记录 `Arg2` 的已选标识。日期命令记录本机时间窗口、窗口内目标和窗口外目标。循环台词命令从 `Arg3` 指定的行开始收集连续普通选项。

| 来源结构 | 数量 |
| --- | ---: |
| 普通选项 | 73 |
| 直接跳转 | 10 |
| 教学选项 | 4 |
| 日期分支 | 1 |
| 循环台词选项入口 | 1 |
| 连续选项区间 | 28 |
| 组内目标引用 | 90 |

90 个目标引用均能在所属剧情组内定位，目标行各有唯一匹配。教学组 `tutorial_01` 有 12 条显式分支记录。`main_32` 含循环台词选项入口。两次独立生成报告使用相同 SHA-256 `974c7a366206a2a318c36a5413595e0df99f892426ec77af4119db6ca8eda27e`。

## 显式分支目标

直接跳转、普通选项和循环选项共用目标校验。
无效目标结束当前交谈，释放界面并保留未完成状态。
合法分支顺序读到末尾时提交完成记录。

批次 3812 通过整合房间的启动链加载原创指令夹具。
三类无效目标均保留进度档原字节。
每次返回后，玩家均能使用计时模式控件。
合法选项自然结束后写档，退出时资源计数归零。
[分支回放收据](evidence/2026-12-02/room-story-branch-release.json)记录输入来源和输出。

## 复验

```powershell
python -B -m tools.npr_room.build_story_room --room $integratedRoom --refresh-reader
python -B tools/npr_room/test_integrated_story_branch_player.py --player $player --room $integratedRoom --resources $resources --output $storyBranchReplay
python -B -m tools.npr_room.story_routes --source $unitySource --inventory $storyInventory --output $storyRoutes
python -B -m unittest tools.npr_room.test_story_routes
```

本机报告位于 `assets_private/npr-room-dev/source-lock/story-routes.json`。

## 原创交谈检查点恢复

交谈控制器持有失败检查点，并在更新时按一秒间隔重试。
提交前核对内容版本，较新内容保持原字节。
重试使用最新阶段，选项和字幕保持可操作。

队列 2381 验证容器版本 2 和内容版本 3 的拒绝写入。
恢复兼容存档后，分别保存选项阶段和结束阶段。
第二个 Player 读回结束状态，并能再次进入选项。
两个进程通过 Vulkan 校验，退出分配归零。
[交谈检查点报告](evidence/2026-11-24/conversation-checkpoint/verification.json)记录结果与来源。

## 主线第三十二章的循环选择

`main_32` 的循环使用第 985 至 988 行的原声台词。
一轮内每句播放一次，换轮时避开上一轮末句。
首句播完后，选项延迟 0.3 秒出现。
点击第 990 行的选项后，跳至第 991 行。
第 998 行的结果台词有独立原声音频。

[批次 2538](evidence/2026-11-25/main32-loop/verification.json)记录两次 Player 的实际音源行号。
第一次在循环时关闭，第二次重开后选中该分支。
此入口为只读剧情片段，原章节完成槽保持原状。
等级 33 的常规入口、场景演出和整章写档待验。

本地生成器为 `tools.npr_room.build_story_route_preview`。
输入为导出工程、剧情清单、音频目录与解码报告。
指定 `--group main_32 --first 985 --last 998` 生成该段。
使用 Player 打开生成的 `project.azureproject`。

[主线批次 2550](evidence/2026-11-25/main32-loop/main-verification.json)用 Release Player 复测中断、重开和选择。五个语音文件与来源一致，两次退出均释放全部缓冲区和图像。

## 玩家生日剧情

[生日当天的交谈](player-birthday.md#生日当天的交谈)从角色按钮进入，七行文本顺序播放。结束后登记原剧情组，中途退出可重开重听。

## 第五组闲谈

[看向企鹅的闲谈](room-voice.md#看向企鹅的闲谈)使用主线第十章的已读标识进入抽取，涵盖第 1227 至 1233 行的六句原声与一行动作。首句期间退出会保留原章节进度，完整播放后登记 `smalltalk_05`。

## 第三十二章的常规房间入口

Player 自然计时结算后保留第三十一章已读，预览也已核对计时后的剧情入口。常规房间的章节表截至第十二章。重连标志、角色交谈入口和第三十二章全段由房间线装配。只读片段在 Player 内从第 990 行选项转到第 991 行并播放第 998 行原声。两种入口的实际到达范围见[主线房间和片段回放](evidence/2026-11-25/main32-loop/main-room-entry.json)。

### 黑场与片尾

剧情阅读器按配置等待黑场淡化和片尾卡片结束。
片尾完成后恢复房间，剧情音乐沿用当前音源的游标调节音量。
片尾卡片由 `--ending-credits` 读取项目自有内容。
清单包含 `cards`、`fadeIn`、`hold`、`fadeOut` 和 `gap`。

窗口 255 的单章编译核对 `main_32` 的 52 行及 16 个语音引用。
公开房间回放核对字幕可见、取消时保留进度和完整播放后的冷开。
实际解锁依赖等级 33、第三十一章完成记录及前置章节装配。
第 24 至 31 章的群组画面扰动接入后，再进行连续章节回放。
[片尾指令与回房收据](evidence/2026-12-04/room-ending-commands-l2.json)

### 相机帧保持

`CameraStop_1` 保持采集时的场景画面，隐藏实时房间界面。
剧情和场景脚本在保持期间继续推进。
时长为零时保留一次采样，值为 −1 时保持至剧情结束或取消。

`azure.screen-frame-hold` 的 `active` 属性由应用控制。
场景身份与输出尺寸决定采样范围。
尺寸变化时，活动请求在新尺寸采样。

窗口 262 的公开回放覆盖两个场景和一次缩放。
三组保持画面逐像素一致，取消及切场后恢复实时画面。
第 13、23 章通过单章编译，第 31 章已核对源参数。
[帧保持收据](evidence/2026-12-04/room-frame-hold-l2.json)

### 屏幕共享与场景音效

`ScreenSharing_1_Play` 和 `ScreenSharing_1_End` 使用剧情指定的下一条演出延时。
共享提示在房间叠层进出。取消、结束及换场会释放提示和音源。
`PlaySE` 使用独立的起播延时、循环方式和停止时间。停止时间为 −1 时，单次音效在自然结束后释放，循环音效在章节结束时释放。

剧情编译器核对音频登记及解码时长。房间装配器通过 `--sound-source` 读取登记的导出工程，将音频和注册文件写入独立项目。
窗口 269 的第 14 章核对第 421、422 和 429 行。该音效为 48,000 Hz、67,620 帧，指令设定两秒后停止。
公开房间的两个原创章节依次验证单次音效、定时停止的循环音效、切场清理及完成记录冷开。
[屏幕共享与音效收据](evidence/2026-12-04/room-scene-cues-l2.json)
