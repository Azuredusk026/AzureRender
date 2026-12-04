# 房间装配清单

正式项目入口为 `examples/npr-room/project.azureproject`。本机兼容工程与正式项目均从 Boot 进入 Room。五个关卡依次为 Boot、Asset Load、Entry、Transition 和 Room。

## 工程入口与装配状态

| 工程 | 角色动画 | 窗景与日时 |
| --- | --- | --- |
| 正式 Room | 5 张动画图共 19 态。角色图有 4 态，并配置左臂与呼吸层。椅子、窗扇、雨幕和暮色各有动画图。 | 晴空和海岸可切换。方向光支持手动晨暮和本地时间，雨幕独立。 |
| 共享只读源 | 统一曲库工程挂载 4 张动画图，共 12 态。角色骨架与正式 Room 使用同一套节点定义。 | 挂载晴空、海岸和单段雨幕。曲库登记 43 项，其中 1 项需要解锁。 |
| 四档天空兼容工程 | 七个角色部件共用 18 态人体图。座椅使用独立的一态图。 | 挂载多云、白天、日落和夜晚，共 11 个天景绘制节点。 |
| 城市兼容工程 | 七个角色部件共用 38 态人体图。 | 城市窗景的购买、开关与冷开已有独立回放。 |

正式 Room 的小样本尚未绑定眼骨。私有兼容工程的头发保有四个眼骨节点，眼骨权重均为零。脸部通过三个形变通道控制视线。坐姿需要核验骨盆、腿部、座面和脚部支撑。

椅窗动作与换杯通过[正式项目联合回放](evidence/2026-12-04/room-weather-matrix-player-l2.json)。连续输入还需覆盖待机回混合时段。

## 参考动画矩阵

| 参考层 | 序列化状态数 | 正式项目验收范围 |
| --- | ---: | --- |
| 身体基础层 | 366 | 动作资产、转场条件、坐姿和道具时序 |
| 注视层 | 1 | 独立眼骨绑定、限角和头眼协同 |
| 表情层 | 20 | 面部曲线、权重与混合 |
| 说话层 | 2 | 语音起止和表情叠加 |
| 附加动作层 | 1 | 叠加参考、掩码和独立相位 |

参考控制器共 390 个序列化状态、504 条状态转场。统计以控制器序列化记录为准。正式工程按可达输入、有效姿态和道具反馈逐项验收。运行时版本五支持固定片段层，多层状态与转场需要独立验证。私有角色验收追踪骨架层级、蒙皮权重、动画采样与视线输出。运行时双眼凝视夹具提供通用接口证据。

## 私有角色眼部绑定

Recovery 的角色骨架有两条眼部链。脸部原始网格的 3,914 个顶点绑定颈和头。五个骨骼表含眼骨的原始渲染器均未向眼骨分配顶点权重。三条视线形变作用于同一组 324 个脸部顶点。

转换器沿渲染器骨骼表补齐父节点。私有脸部保留两条蒙皮绑定和 57 个形变，头发保留两条眼部链。独立眼骨交付需要私有角色的有效眼部顶点绑定、角色动画层采样和 Player 视线回放。

## 参考窗景矩阵

| 参考编号 | 装配状态 |
| --- | --- |
| 11–14 | 本机四档天空兼容工程挂载白天、日落、夜晚和多云。 |
| 20、22、25 | 城市、甜点和摩天轮分别有独立历史工程。待接入共享验收入口。 |
| 0–10、15–19、21、23–24、26–28 | 22 个条目待装配。正式项目的雨幕、晨暮与海岸样例覆盖独立功能回归。 |

300 帧 Player 回放覆盖四档天空、回到多云并再次切换白天。独立 Player 冷开在首个房间绘制帧恢复白天。两次退出的缓冲和图像计数均为零。

29 个编号和引用校验见[装配核验收据](evidence/2026-12-04/room-assembly-l2.json)。雨场、雷雨和雪需要独立输入与同档验收。正式项目的单档雨幕保留干湿状态及过渡相位。

## 复验入口

Room 与 UI 使用同一个注册曲库作为只读输入。以正式项目为基础，使用 `build_music_room` 生成各自的新目录。素材源、资产元数据、运行缓存和存档按装配入口分配。元数据与存档写入受管目录，源端保留原始内容。

运行前在受管目录准备输出路径。参考目录可以通过只读索引工具重新生成。

```powershell
python -B -m tools.npr_room.animator_inventory --source $recoveryProject --output $workRoot/animation-graph.json
python -B -m tools.npr_room.window_scene_inventory --source $recoveryProject --output $workRoot/window-scenes.json
python -B -m tools.npr_room.build_music_room --room examples/npr-room --registered-room $registeredRoom --output $workRoot/shared-room
python -B -m tools.npr_room.test_room_sky_cycle_player --project $skyProject --bindings $skyBindings --player $player --resources $resources --cache-seed $cacheSeed --output $workRoot/sky-check --phase Cloudy --phase Day --phase Sunset --phase Night
```

`$registeredRoom` 指向只读统一曲库工程。天空使用 `room-time-sky/project.azureproject` 及同目录的 `window-time-receipt.json`。验证器将素材挂载到受管项目副本，再以独立 Player 进程核对首轮切换和存档冷开。
