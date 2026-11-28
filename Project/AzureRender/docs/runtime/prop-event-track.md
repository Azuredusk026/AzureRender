# 物件动作事件轨

项目使用同一条动作时钟协调角色动作和物件提示。每个动作绑定一个项目输入、一个角色状态及按时间排序的物件事件。事件通过场景节点 ID 写入目标动画器状态。

## 动作绑定

`tools/bind_animation_actions.py` 读取绑定配置、关卡和项目资产目录，生成 `actor-graph.json` 与 `action-driver.lua`。角色节点使用同一固定速率动画图，并以配置指定的空闲状态启动。动作片段通过模型中的索引定位，可用名称核对。项目将生成的图部署到角色动画器引用的位置，并将驱动脚本挂到关卡节点。

`requires` 指定请求时物件节点允许处于的状态。需要反向打断的动作在 `interrupts` 列出可以接替的活动动作。运行时核对物件状态和全部角色状态后，取消前一个动作时钟的待发事件，再启动新动作。项目可在事件上配置 `restart`，使处于同一状态的目标切换到配置的重播状态。

生成的动作完成边使用 `publishState` 将过渡后的状态发布到实体动画器，供脚本读取。需要发布的完成边使用正时长和非循环源状态。角色姿态与物件变换均由各自节点持有。角色的上身、头和眼睛姿态可由项目按帧更新。

混合期间排队的动作在当前混合结束时启动。本帧剩余时间继续推进新动作。片段时钟按播放速率推进，混合按墙钟推进。选择当前状态会清除排队请求，并保留当前片段时钟。

## 本地回放

`tools/test_reversible_prop_layers_player.py` 从公开立方体生成原创角色、提示物件和窗扇。固定输入回放开、反向关闭、重开、重复开和最终关闭，检查提示时钟、窗扇角度和渲染器实际使用的关节旋转。姿态采集由 `AZURE_RENDER_POSE_TRACE` 指定请求文件。请求声明帧上限及节点和关节范围，输出写入请求所在目录的 `pose-frames.jsonl`。

[主线三入口与公开庭院收据](../acceptance/nr/evidence/2026-11-27/reversible-prop-layers-mainline.json)

[动画中断与重开收据](../acceptance/nr/evidence/2026-11-28/reversible-action-clock-7bd483a.json)

[主线动画回归](../acceptance/nr/evidence/2026-11-28/reversible-action-clock-mainline.json)记录帧时钟、Lua 轨迹与三入口回放。
