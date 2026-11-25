# 开关窗时的窗扇和椅子

开窗与关窗分别使用原角色控制器的 `Wild001_Motion8_OpenWindow` 和 `Wild001_Motion9_CloseWindow`。两段动作均在第 0.237037 秒触发椅子，在第 0.246832 秒触发窗扇。开窗声位于第 4.500539 秒，关窗声位于第 4.349515 秒。动画装配使用前两处道具事件。

`WindowAnimationCtr` 驱动原场景变换 7740。窗扇网格 7176 和玻璃 7230 随此父节点移动。椅子位于变换 7570。房间给椅子绑定保留原网格和材质的静态模型，由 `ChairAnimationCtr` 的源姿态驱动场景节点。房间保留供其他入口引用的椅子动画模型。

## 动作与复位

房间的 `setHeroineState` 接收原动作名，驱动角色和道具。项目在启动时使用窗扇及椅子的源待机姿态。开窗、关窗、再次开窗各使用一次独立的原控制器采样。动作切换时，椅子回到 `Chair_Idle`。窗扇按已经收到的事件停在对应的开或关端点。若在窗扇收到开窗事件前打断，窗扇仍停在关闭端点。

原游戏由 `NextActionSelector` 结合计时状态、音乐盒优先级、随机抽选与冷却决定何时发出动作。本单元提供从选定动作到角色、窗扇和椅子的播放入口。验收副本用屏幕按钮发出指定动作，便于分别检查开、关、再次打开和中途打断。

原 Avatar 的两段动作均以每秒 30 帧采得 282 个姿态。每个角色部件保留前 43 段剪辑，开窗和关窗分别占用索引 43、44。两段剪辑各含 57 条直接控制脸部的曲线。窗扇和椅子以每秒 60 次采样，三次动作共 1,803 帧，相同姿态共用记录。窗框和椅子的可见网格随动作移动，玻璃节点沿用房间的可见性配置，其世界变换单独核验。

## 复现

在 AzureRender 目录运行。源工程、角色 Avatar 和导出房间均从本机授权内容目录读取。`$layout` 提供相同 Unity 版本的 `Packages/manifest.json` 和 `ProjectSettings/ProjectVersion.txt`。输出使用不同的受管子目录。

```powershell
python -B tools/npr_window_props/source.py --source $source --unity $unity --output $reference
python -B tools/npr_window_props/stage.py --room $inputRoom --pipeline $pipeline --source $reference --output $propRoom
python -B tools/npr_window_props/heroine.py --source $source --pipeline $pipeline --catalog $catalog --layout $layout --unity $unity --room $propRoom --output $probe
python -B tools/npr_window_props/assemble.py --room $propRoom --pipeline $pipeline --catalog $catalog --source $source --probe $probe --output $room
python -B tools/npr_window_props/replay.py --player $player --pipeline $pipeline --room $room --with-heroine --output $play
python -B tools/npr_window_props/verify.py --source $reference --room $room --play $play --output $verification
```

源采样在 Unity 中加载两个实际道具控制器，按角色剪辑中的事件时刻触发，并以每秒 60 次记录局部姿态。Player 回放读取实际场景节点的平移、旋转和缩放。世界变换对照分别使用 Player 读数和原场景导入矩阵，从父级逐层计算到窗框、玻璃与椅子。

## 验收结果

批次 2833 在同一存档连续启动两次 Release Player。第一次运行依次开窗、关窗、再次开窗，每段记录 601 帧。开窗和关窗期间椅子的最大转角分别为 87.55082° 和 87.92145°。第二次启动时窗扇关闭。开窗约 0.1 秒时打断，窗扇仍关闭。约 5 秒时打断，窗扇停在打开端点，局部 Z 为 0.31382459。两次打断均使椅子与角色回到待机。

两次进程共对照 2,120 组姿态。窗扇父节点、窗框、玻璃和椅子的世界矩阵元素最大误差约为 `6.60 × 10⁻⁸`。Player 轮询确认角色七个部件的剪辑索引和播放时刻一致。另对照烘焙剪辑与原 Avatar 的 161,304 个局部变换，旋转误差小于 0.000006°。房间工程路径、逐帧记录和截图摘要见[验收收据](verification.json)。

## 主线联合房间

主线在双栏笔记与企鹅动画的房间用验收按钮调用既有动作入口，复验开关窗、椅子联动、打断归位及冷重开。[主线回放](main-room.json)记录角色七部件、窗扇、窗框、玻璃和椅子的同帧姿态。
