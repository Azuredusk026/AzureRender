# 计时语音来源与选择

> 状态为 P3 局部验收。原版语音、分组选择及动作提示点已核对，房间自动播报和角色动作沿运行路线验收。

Recovery Windows 在番茄钟与正计时中使用 18 类计时语音。清单逐条登记 190 个剧本指令，引用 113 份经过原生解码的音频，保留七种语言、原剧情编号、表情、视线与唇动开关。

| 选择条件 | 原版阈值 | 触发概率 |
| --- | ---: | ---: |
| 长时创作开始 | 120 分钟 | 60% |
| 连续创作开始 | 距结束至多五分钟 | 90% |
| 短时创作后的休息 | 创作至多十分钟 | 20% |
| 长时创作后的休息 | 创作至少 50 分钟 | 20% |
| 长时创作完成 | 创作至少 240 分钟 | 60% |
| 短时创作完成 | 创作至多 40 分钟 | 20% |
| 番茄钟中途结束 | 计时标记为中途结束 | 50% |

Lua 选择器按原选择器的顺序判断。番茄钟与正计时分别保存随机候选，按原本地化标识去除两种模式共享的台词。测试覆盖边界时间、首轮条件、选择优先级、成组去重和随机列表重建。

## 跨轮抽取

普通番茄钟与正计时各有 15 组开始语音。常规结束语音分别有 20 组和 15 组。每轮洗牌后依次取出候选。当新一轮首条恰好是上一轮末条时，选择器先取出该条，再追加到队尾。玩家再次开始或结束计时即可触发下一次抽取。同类语音在两种模式间按原本地化标识去重。候选次序属于本次运行，计时模式写入 `timer-mode` 档位。

批次 2836 使用两个正常 Player，各从房间控件执行 30 次开始与结束。回放固定抽签顺序，使第二轮首个候选与上一轮末条相同。两种模式均播放完整的两轮开始语音，合计按源行和音频摘要核对 65 组开始与结束语音、120 次播报。第三个 Player 从生产脚本冷重开，读取正计时模式并播放开始语音。[逐次抽取与原声收据](evidence/2026-11-26/timer-voice-rounds/verification.json)

本机工程位于共用生成目录的 `runs/20261126-005939-room-timer-start-rounds-5e2b56/room/project.azureproject`。复验入口为 `tools/npr_room/room_runtime.py replay test_timer_rounds_player`，提供 `--room`、`--catalog` 和新的 `--output` 目录。

## 动作提示点

清单将 16 个动作编号指向原状态和动画片段。每个等待动作的指令均有源 `PlayPomodoroVoice` 提示点。动作 67 的提示点 2 位于起始片段，提示点 1 位于循环片段，清单保留原退出时刻和状态转场。四个先说话再触发动作的指令保留其时序标记。

任务 1756 和 1757 生成相同的来源清单，SHA-256 为 `e1383d4cd4603a46472874542038dda34ed9aaac287cfa21cdb31006cadbf73f`。清单位于 `assets_private/npr-room-dev/source-lock/timer-voice-motions.json`。动作采样、播放中断和房间内提示点对账按 P3 至 P4 运行流程验收。

## 复验

```powershell
python -B -m tools.npr_room.timer_voice --source $unitySource --inventory $stories --audio-catalog $audioCatalog --audio-probe $audioProbe --animator $animator --output $receipt
python -B tools/npr_room/test_pomodoro_runtime.py --lua $luaLibrary
```

## 主线房间

主线普通房间通过开始与结束按钮复验两种计时模式的跨轮语音。固定抽取次序覆盖 65 组原声，冷重开使用生产随机选择并恢复正计时。[主线收据](evidence/2026-11-26/timer-voice-rounds/main-room.json)记录每组原声、两轮抽取顺序和冷启动结果。
