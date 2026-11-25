# 看向企鹅的角色动画

`smalltalk_05` 使用 `Character_Animator_ForScript.controller`、`CharacterAvatar` 和房间中的七个角色部件。角色从待机转向企鹅，保持注视后转回。控制器的身体层、视线叠加层、表情层、说话层和 `plankshake` 依次参与求值。五层的 Avatar 遮罩引用均为空。上半身、颈部和头部的作用范围由片段实际绑定的关节决定。`plankshake` 权重为 0.5，每 4.5 秒循环一次。

## 剧情行和动作

| 原版行号 | 身体参数 | 表情参数 | 视线比例 | 声音 |
| --- | ---: | ---: | ---: | --- |
| 1227 | 保持 | 0 | 0 | 第一句 |
| 1228 | 0 | 12 | 0 | 静默 3 秒 |
| 1229 | 0 | 保持 | 1 | 第二句 |
| 1230 | 14 | 保持 | 0 | 第三句 |
| 1231 | 保持 | 7 | 0 | 第四句 |
| 1232 | 0 | 13 | 0.5 | 第五句 |
| 1233 | 保持 | 0 | 0 | 第六句 |

视线使用原配置的一秒二次缓出。表情切换耗时 0.25 秒。语音开始时逐渐张口，淡入为 0.1 秒，停止后的淡出为 0.25 秒。角色回到待机后，中性嘴形的三个权重分别为 0.523、0.325 和 0.209。身体叠加层继续沿场景时钟运行。

## 房间装配

在引擎目录运行以下命令。`$source` 指向授权导出工程的根目录，`$catalog` 指向本机房间来源目录。`$room` 是含第五组闲谈的房间，`$pipeline` 是房间线的 AzureRender 源码目录。`$skeleton` 是原房间面部模型的骨架检查结果，`$baseFace` 是七部件姿态收据锁定的面部模型。各输出参数应指向受管任务内的新目录。

```powershell
python -B tools/npr_penguin/source_reference.py --calibration-only --unity $unity --source $source --catalog $catalog --room $room --output $calibration
python -B tools/npr_penguin/stage.py --room $room --source $source --catalog $catalog --pipeline $pipeline --skeleton $skeleton --base-face $baseFace --calibration "$calibration/Unity/penguin-gaze-hips.json" --output $assembled
```

装配器检查源控制器、Avatar、面部骨架和原片段，给待机、转头、保持、转回四个片段写入面部权重。在追加了其他动画的房间中，还会逐项核对原动画、访问器、缓冲视图、网格、材质和骨架。角色的视线和普通回应共用房间表情求值器。房间线可直接装入生成的项目，也可按相同命令重建。输出项目自带来源和装配记录 `penguin-layer-receipt.json`。

## 回放和对照

```powershell
python -B tools/npr_penguin/replay.py --room $assembled --pipeline $pipeline --player $player --output $play
python -B tools/npr_penguin/interrupt.py --tested-room "$play/room" --pipeline $pipeline --player $player --output $interrupt
python -B tools/npr_penguin/source_reference.py --unity $unity --source $source --catalog $catalog --room $assembled --trace "$play/expressions.json.gz" --output $reference
python -B tools/npr_penguin/compare.py --room $assembled --original $room --pipeline $pipeline --catalog $catalog --reference "$reference/Unity" --play $play --output $comparison
python -B tools/npr_penguin/live.py --tested-room "$play/room" --pipeline $pipeline --player $player --output $live
python -B tools/npr_penguin/ordinary.py --tested-room $assembled --pipeline $pipeline --player $player --output $normal
```

回放从房间的谈话按钮进入。测试档已完成第十章，测试副本固定抽选输入并记录角色组件。Player 输出连续画面、七个部件的当前及前一片段、混合比例、逐模拟步的实际表情参数和语音播放状态。原控制器使用同一组行号、时步和语音开关，在原 Avatar 上独立求值。骨骼对照将 Player 输出的旋转与位移叠加到原控制器单独求得的身体姿态，再对照完整控制器。面部对照逐项检查 57 个目标。

## 实测结果

批次 2789 从第七组闲谈所在的房间版本启动 Player，在 1280 × 720 下连续采集 1,003 帧。七个部件经过片段 0、37、38、39、0，764 次原生状态观察均保持部件间的片段和时间一致。第 1228 行静默 180 个模拟步，持续 3 秒。批次 2790 在保持注视的片段 38 关闭窗口，随后用同一存档冷启动。七个部件恢复待机，三项中性嘴形恢复，未读剧情从第一句重新播放。

批次 2791 按采集过程的 1,539 个模拟步重放原控制器。87,723 项面部权重的最大绝对误差为 0.00002886。11 个关节共比较 16,929 次旋转，最大角度误差为 0.03979°，髋部局部位移的最大误差为 0.00004616 个场景单位。四个身体片段另经 Unity 直接采样，26,277 项面部权重的最大绝对误差为 0.000000084。

批次 2798 以普通交互时钟播放六句原语音，记录 2,093 个模拟步。每句实际说话步长的总和与对应音频时长相差至多 0.027 秒。固定时钟的连续画面用于检查姿态、层权重和转场，语音时长以普通交互回放为准。

批次 2799 从真实房间依次点击 23 组普通回应。每组检查了两次有声音素采样、选定表情、字幕结束和中性嘴形恢复。第 24 次点击避开上一组。装配项目、完整连续画面、原控制器采样和各批次的文件摘要见[验收记录](verification.json)。

## 主线房间回放

主线房间使用共用 Release 复验看向企鹅的六句原声、静默动作、七个角色部件同步、中断后归位与 23 组普通回应。[实景收据](main-room.json)登记预览、Player 与来源分支的测量。
