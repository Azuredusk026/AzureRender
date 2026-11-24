# 计时回应的字幕与语音制作

## 来源与夹具

晨间工作回应 `clickheroine_work_morning_001` 对应原版清单第 1696 行。
房间线的工作点击收据记录了通用和夜间的 28 个不同标识。
此处用晨间标识索引独立小项目，项目内的七语字幕与测试音均单独制作。

夹具将七种语言的回应文字保存在七个节点的交互提示字段中。
工作状态下点击角色，脚本按所选语言读取文字、设置字幕，并播放角色绑定的语音。
窗口下半部列出固定校样。回放逐像素比较字幕区与相应校样，并检查每次点击增加的播放次数。
该回放使用固定的晨间回应。系统时钟分段与原版回应轮换见房间线收据。

## 字幕制作

在编辑器中选择 `caption-Pt`，修改交互提示，保存并重开项目。
在 Player 中进入工作状态，分别选择每种语言，再点击角色。
葡萄牙语的基线字幕为“O lápis está pronto.”，编辑目标为“Vamos abrir o caderno.”。
其余六种语言沿用各自的原文。

从引擎目录运行回放。`$editor` 为 Release 编辑器，`$player` 为支持游戏界面点击的媒体工作间 Player。
`$output` 指向受管任务内的新目录。

```powershell
python -B tools/test_editor_reply_locales.py --editor $editor --player $player --output $output
```

## 七语点击结果

批次 `2589` 在编辑前和重开后各执行七次点击。
两轮画面均与对应语言的校样逐像素相符，仅葡萄牙语字幕有变化。
每次点击新增一次播放，每轮日志均指向同一份独立测试音。
[七语结果与程序摘要](captions.json) · [字幕截取、原始画面与操作记录](captions.zip)

## 语音缺失与重绑

批次 `2594` 分别验证了文件缺失和文件损坏。
项目缺少绑定的语音时，Player 在启动阶段退出，返回码为 1。
诊断列出 `assets:/reply.wav`，作者可据此定位资源。

同一路径放入截断的 WAV 后，Player 可以进入项目。
葡萄牙语与日语点击均显示各自的字幕，播放启动数为 0。
呈现诊断记录 `Truncated WAV container`。

在编辑器中将角色音源绑定到有效的 `retake.wav`，保存并重开项目。
复验时保留了损坏文件，七次点击均使用新音源，七语字幕与校样一致。
[诊断与修复结果](recovery.json) · [启动日志、字幕与重绑操作](recovery.zip)

以字幕回放生成的项目为输入，`$recovery` 指向受管任务内的新目录。

```powershell
python -B tools/test_editor_reply_voice_recovery.py --editor $editor --player $player --project $project --output $recovery
```
