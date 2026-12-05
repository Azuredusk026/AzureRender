# 转椅接触夹具

从 AzureRender 工程根目录运行 `python -B -m tools.npr_room.seat_study <输出目录>`。附加 `--alternate` 可生成抬高 160 毫米的旋转父节点与扶手侧机位。两处夹具使用仓内的 CC0 角色和程序化场景。

在 AzurePlayer 打开生成的 `project.azureproject`。按 T 转椅，按 R 起身或坐回，站立时按 H 打开或关闭窗扇。使用 `actions.json` 可按固定 30 帧每秒回放。记录 `runtime.json` 与 `pose-frames.jsonl` 后，用 `python -B -m tools.npr_room.verify_seat_study <记录目录>` 核验。记录使用房间验收回放的光栅姿态跟踪接口，选择角色、椅座、扶手、地板和窗扇。

夹具度量骨盆相对椅座的漂移、支撑面净距和窗扇角度。刚体碰撞、衣料形变、持物和窗把手接触由正式房间验收覆盖。

公开房间候选用 `tools.npr_room.room_contact_study` 从原工程生成。`--review` 启用接触验看机位。窗扇仍由 H 键操作。
