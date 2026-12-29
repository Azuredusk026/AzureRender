# 物件动作事件轨

项目使用同一条动作时钟协调角色动作和物件提示。每个动作绑定一个项目输入、一个角色状态及按时间排序的物件事件。事件通过场景节点 ID 写入目标动画器状态。

## 动作绑定

`tools/bind_animation_actions.py` 读取绑定配置、关卡和项目资产目录，生成 `actor-graph.json` 与 `action-driver.lua`。角色节点使用同一固定速率动画图，并以配置指定的空闲状态启动。动作片段通过模型中的索引定位，可用名称核对。项目将生成的图部署到角色动画器引用的位置，并将驱动脚本挂到关卡节点。

`requires` 接受一项道具条件或由多项条件组成的列表。
每项条件指定一个道具节点及允许的动画状态。
条件中的节点须各不相同。
动作启动前须满足全部条件。

`interrupts` 列出可以接替的活动动作。
运行时核对道具和角色状态后，取消前一个动作的待发事件，再启动新动作。
事件的 `restart` 字段指定同状态下的重播状态。

生成的动作完成边使用 `publishState` 将过渡后的状态发布到实体动画器，供脚本读取。需要发布的完成边使用正时长和非循环源状态。角色姿态与物件变换均由各自节点持有。角色的上身、头和眼睛姿态可由项目按帧更新。

混合期间排队的动作在当前混合结束时启动。本帧剩余时间继续推进新动作。片段时钟按播放速率推进，混合按墙钟推进。选择当前状态会清除排队请求，并保留当前片段时钟。

`new_bound_action_player()` 的 `is_settled()` 在活动动作结束、返回混合完成且各角色均处于编排的待机状态时返回真。调用方在该帧的 `update(dt)` 后查询。动作绑定的 `blendSeconds` 对应动画图返回待机的混合时长。

关卡保存记录编排的动画状态和初始片段时间。磁盘重开按这些值建立新会话。运行期间的提示队列、片段进度和运行时姿态层归属于各自会话。

## 本地回放

`tests/python/test_reversible_prop_layers_player.py` 从公开立方体生成原创角色、提示物件和窗扇。固定输入回放开、反向关闭、重开、重复开和最终关闭，检查提示时钟、窗扇角度和渲染器实际使用的关节旋转。姿态采集由 `AZURE_RENDER_POSE_TRACE` 指定请求文件。请求声明帧上限及节点和关节范围，输出写入请求所在目录的 `pose-frames.jsonl`。

[主线三入口与公开庭院收据](../acceptance/nr/evidence/2026-11-27/reversible-prop-layers-mainline.json)

[动画中断与重开收据](../acceptance/nr/evidence/2026-11-28/reversible-action-clock-7bd483a.json)

[主线动画回归](../acceptance/nr/evidence/2026-11-28/reversible-action-clock-mainline.json)记录帧时钟、Lua 轨迹与三入口回放。

[关卡磁盘重开收据](../acceptance/nr/evidence/2026-12-01/prop-event-disk-reopen.json)记录保存关卡后的状态、提示边界和片段时钟。

## 集成房间的检查动作

`room-inspection.azureproject` 使用集成房间的现有资产挂载。
打开该工程后，Player 经启动、资源加载和过渡进入房间。
按 **Y** 切换窗的就绪状态。房间启动时，窗处于锁定状态。
按 **I** 请求检查。椅子状态符合条件且窗已就绪时，标记短暂显示。

[房间装配工具](../../archive/npr_room/build_room_inspection.py) 接收源工程和椅子、窗的节点标识。
工具在源工程同目录生成检查入口和 `inspection` 挂载。
[Player 回放工具](../../archive/npr_room/test_room_inspection_player.py) 检查启动顺序、动作时序与标记显隐。

椅子条件读取场景中已有的动画状态。
窗节点的就绪状态由房间检查脚本管理。
窗扇和杯子的动画槽位待接入。

## 统一房间开窗

在 [NPR Room 工程](../../examples/npr-room/project.azureproject)进入房间后，按 **H** 切换窗扇的开闭状态。角色伸出右手，左臂遮罩层沿自己的相位播放。窗扇随角色动作事件滑动，抵达目标位置后保持该状态。角色回到待机后可以再次操作。

**G** 切换窗景，**F** 切换雨幕。三项操作分别使用项目输入和各自的节点状态。[固定输入回放](../../examples/npr-room/tests/room-window-replay.json) · [开关窗验收](../acceptance/npr-room/evidence/2026-12-03/room-reversible-sash-l2.json)

窗扇到位且动作组的待机混合完成后，角色短暂回望。回望使用同一个权重驱动各部件的表达姿态。权重归零后原姿态配置恢复。正式 Player 的四次回望首帧混合值均为 1.0。[回望时序验收](../acceptance/npr-room/evidence/2026-12-04/room-settled-glance-player-l2.json)

`room-character-binding.lua` 的 `actors` 登记身体动作节点，`look` 按节点登记回望表达姿态。多部件角色通过同一关卡的 Prefab 和项目相对挂载装配。角色模型沿用各自的 UUID，回望数据用完整骨骼路径和对应的骨架指纹校验。 [回望验收](../acceptance/npr-room/evidence/2026-12-03/room-mounted-look-l1.json)

`opening` 和 `closing` 登记各自的椅子就绪状态、动作时长和事件。两侧均在 0.237037 秒发送椅子事件，在 0.246832 秒发送窗扇事件。

同一固定步按该顺序写入两个动画状态。角色、椅子和窗扇各自发布完成态后，下一次操作可以启动。座椅及角色以 Prefab 局部锚点放置。 [座椅与开窗验收](../acceptance/npr-room/evidence/2026-12-03/room-chair-open-l1.json) · [关窗与回座验收](../acceptance/npr-room/evidence/2026-12-03/room-chair-close-l1.json)

统一房间的私有挂载回放覆盖开窗、关窗、再开和回待机。验收记录椅窗起动、七部件回座、六部件回望、雨中换景及固定镜头下的手部遮挡。 [连续往返验收](../acceptance/npr-room/evidence/2026-12-03/room-private-roundtrip-l2.json)

## 房间姿态预览

`room-pose-study.azureproject` 使用同一集成房间和检查动作。
房间中的自有角色采用基础动作和四个命名骨骼层。
按 **U** 暂停或继续头部层。继续时沿用暂停时的相位。
基础动作、其余骨骼层及检查标记随固定步推进。

装配工具的 `--pose-rig-report` 接收自有角色的骨架报告。
使用 `AzureExpressionPoseTests --inspect` 检查 `assets_public/resource_validation/game/assets/character.gltf`。
将输出报告传给装配工具。回放工具通过 `--check-layers` 检验各层时序。

## 房间雨幕

正式房间按存档选择晴空或海岸窗景。按 **F** 切换雨幕，淡入和淡出各持续 0.3 秒。
天气槽 `room-weather` 保存干燥或落雨目标。缺省使用关卡状态，冷开恢复已选稳态。
雨幕的父节点采样 `AZURE_node_opacity`，落雨层随独立时钟推进。
渐变期间的最后一次选择在当前渐变结束后生效。

透明雨线位于实体窗框后方，各自沿竖直方向循环下落。
按 **G** 切换海岸窗景，雨幕继续沿当前相位下落。
[天气同档回放](../acceptance/npr-room/evidence/2026-12-04/room-weather-matrix-player-l2.json)记录两种窗景、晨暮、干湿八种组合，以及冷开的落雨、暮景和海岸。
[房间回放收据](../acceptance/npr-room/evidence/2026-12-04/room-rain-fade-l2.json)记录玻璃区色差、前景色值和窗椅时序。

装配工具通过 `--rain-study` 生成 `room-weather-study.azureproject`。
两种工程共用雨幕资源生成函数与输入脚本。
[天气回放工具](../../archive/npr_room/test_room_window_rain_player.py)支持正式房间和独立天气工程。
