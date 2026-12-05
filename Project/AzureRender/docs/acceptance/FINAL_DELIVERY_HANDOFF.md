# 终态验收与一键启动清单

2026 年 12 月 5 日，本机验收。七条工作线中六条已归档，中庭性能待签收。
物理、操控、角色、海天、房间和界面均已归档。
中庭终版路线的帧耗超过目标。聪音的实机功能和画面还原分项记录。

## 本机启动

打开 [启动文件夹](../../../../../FYP-coordination/FINAL_LAUNCH/)，双击表中快捷方式。
中庭和聪音通过本机 Python 校验输入，首次启动需要准备独立会话。
保留各入口所在的运行目录。私有原图集、字体和音频仅供本机授权验收。

| 工程 | 快捷方式与入口 | 工程文件，相对 `D:/Projects/FYP/Project/AzureRender/` |
| --- | --- | --- |
| 帝江号与莱万汀 | `Atrium.lnk` · [启动漫游](../../build/runs/20261205-140055-atrium377-final-8b42a1/Launch-Atrium.cmd) | `build/interactive/20261205-140055-atrium377-final-8b42a1/project/playable.azureproject` |
| 聪音统一房间 | `Room.lnk` · [启动房间](../../build/runs/20261205-150857-ui379-postscript-closure-e28e98/Launch%20Room.cmd) | `build/user-runs/room-final-379-release/room/project.azureproject` |
| 海天 | `OceanClouds.lnk` | [projects/OceanClouds/project.azureproject](../../projects/OceanClouds/project.azureproject) |
| 海天与网格 | `OceanCloudsMesh.lnk` | [projects/OceanCloudsMesh/project.azureproject](../../projects/OceanCloudsMesh/project.azureproject) |

- **漫游**　单击聚焦，WASD 移动，Shift 跑步，鼠标转向，滚轮缩放。Esc 释放鼠标，Alt+F4 退出。R 重载可能停顿约 17 秒。
- **房间**　默认 720p，初始档已完成 `main_32`，等级为 33。再次启动沿用会话存档。在启动脚本所在目录运行 `& '.\Launch Room.cmd' --height 800` 或将高度设为 `1080`。打开曲库试听《Without You》，切换窗景并重启核对存档。
- **海天**　两项快捷方式均使用[窗口 325 的播放器](../../build/runs/20261205-004315-ocean325-isolated-coverage-7799dd/runtime/bin/AzurePlayer.exe)和配套资源。分辨率为 1920 × 1080。观察太阳附近的高光和网格浮标。横移数据见海天双景收据。

## 中庭联合性能

[正式路线](nr/evidence/2026-12-05/atrium-final-joint-377.json)采用 109 体场景 `932bc000` 和待机、走、跑原生混合。
每场 1080p、780 帧，计分段为第 301 至 780 帧。两场均按实际桌面负载计分。

| 场次 | GPU P95，目标 ≤ 16.6 ms | CPU P95，目标 ≤ 8 ms | 启动占用 | 峰温 |
| --- | --- | --- | --- | --- |
| 空缓存 | 38.285 ms | 9.008 ms | 26% | 87 ℃ |
| 复用缓存 | 38.986 ms | 8.857 ms | 30% | 87 ℃ |

第 301 至 450 帧，镜头避让可见玻璃栏板，镜臂缩至 0.367 至 1.183 米。
头发与衣物遮住大半视野。诊断场主绘制和不透明快照平均耗时分别为 19.521 和 9.230 ms。
[分段诊断](nr/atrium-mask-emissive-l2.md)记录了镜位、降频与重载耗时。

[另一组镜位](nr/evidence/2026-12-05/atrium-lit-fabric-production.json)的 GPU P95 为 15.318 和 15.965 ms，CPU P95 为 6.621 和 6.840 ms。
终版以表内实测为准。13 帧同版本重放的 91 项检查通过，最大差一个色阶。
六次卸载均为零缓冲、零图像。

## 专项验收

| 项目 | 实测范围与结果 |
| --- | --- |
| [中庭碰撞](nr/evidence/2026-12-04/rear-region-batch.json) | 0.14 米、0.20 米半径各扫 37,313 片，贯穿为零。固定路线原始 26/29，按可见地面校正第 31、37、55 条后为 29/29。 |
| [自由漫游](nr/evidence/2026-12-04/atrium-free-look-932bc000-l2.json) | 3,562 帧镜臂、视线和胶囊零侵入，35 个检查点通过。第 75 条为 53.34° 陡坡，两侧开放边缘可下落。上阶足部局部相交约 1.57 毫米。 |
| [莱万汀](nr/evidence/2026-12-05/laevat-lighting-live.json) | 服饰四独占内区 18,179 像素的 SSIM 为 0.950161，含轮廓和遮挡为 0.906427。[虹膜](nr/laevat-fixed-material-qualification.md)通过 254/255 点，余下一点蓝通道差 2/255。 |
| [海天双景](nr/evidence/2026-12-05/spatial-isolated-coverage.json) | 1080p 热测每场 90 帧，纯海天与网格场景 GPU P95 分别为 7.126 和 7.548 ms。两景偏轴跳变均为 110.412，限值 110.62。固定与横移 28 对画面最低 PSNR 为 42.24 dB，公共八机位最低 61.90 dB。43 次卸载通过。 |

## 聪音联合验收

| 项目 | 覆盖范围 |
| --- | --- |
| [三档实机](npr-room/evidence/2026-12-05/final-private-room-l2.json) | 1280 × 720、1280 × 800、1920 × 1080 各通过六组操作并正常退出。覆盖五场景进房、天气窗景、笔记待办、计时日历、曲库和剧情回看。 |
| [五层 390 态](npr-room/evidence/2026-12-05/room-source-state-replay-l2.json) | 364 段身体动作中，361 段按正式时序绘制，3 段用定帧验证。另有 2 个条件态、20 个表情、2 个口型及两个叠加层。双眼骨独立驱动。 |
| [坐姿](npr-room/evidence/2026-12-05/room-seated-contact-l2.json)与[窗景](npr-room/evidence/2026-12-05/room-all-windows-l2.json) | 静坐、起身和返回共抽查 17 帧，衣物与椅面相交为零，脚尖和脚跟间隙约 1 毫米。29 种窗景逐项验绘，三档联验采用抽样。 |
| [进度与日历](npr-room/evidence/2026-12-05/room-mainline-rules-quick-l2.json) | 13.547 秒校验 32 章、494 条主线语音引用、积分及日历。[待结算恢复](npr-room/evidence/2026-12-05/room-window-pointer-and-timer-recovery-l2.json)覆盖 480 游戏秒及滚轮选窗。 |
| [曲库与剧情](npr-room/evidence/2026-12-05/room-mainline-final-native-l2.json) | 实机完成 `main_32`，冷开可播第 43 曲《Without You》。35 级进入 `later_01`，按序实播 13 段语音。[同档冷开](../../build/runs/20261205-150857-ui379-postscript-closure-e28e98/verified-cold-800.json)核对九项存档、书架 `Book_4`、回看及切歌。 |
| [事件审计](../../build/runs/20261205-104100-room364-callback-effects-54d175/room-491-event-audit.json) | 491 条中，404 条确认完整效果，4 条确认部分效果，30 条已绑待验，9 条待绑。另有 42 条桌面无效果，2 条缺源定义。 |

私有包将原图集绑定到 35 个控件，并加载两种字体。三档操作在补齐动作 1201 前完成。
[最终启动清单](../../build/runs/20261205-150857-ui379-postscript-closure-e28e98/room-private-lock.json)包含 4,330 项输入，后日谈单独以 800p 验证。

35 级验收档使用隔离会话加速游戏时钟。正式结算将角色从 33 级升至 35 级。
约 23,817 游戏秒对应 74.125 秒实跑。默认启动档保留 33 级进度。

[同机位光照](npr-room/night-room-rendering.md)在 720p 下的夜晚、多云整帧 SSIM 分别为 0.6437、0.7068。
亮度平均绝对误差分别为 38.91、51.60 色阶。多云参考帧带有字幕。
三档计时圆环边界与参考图最多相差 8 像素。面部、桌面暖区、局部阴影、星空和部分界面图标仍有可见差异。

## 引擎能力与交付记录

- 渲染支持[逐视图材质模板测试](../runtime/material-stencil.md)、[局部光逆平方衰减](../runtime/local-light-attenuation.md)和[多体积辐照选择](../runtime/irradiance-volumes.md)。海天使用低分辨率云追踪、时域重建、高斯拉道求积与方向覆盖。
- 角色与交互支持网格球扫、镜臂避障、原生多层混合、动画事件和[界面输入与存档](npr-room/player-interfaces.md)。
- 主干从 `4853b26` 接管，验收材料提交为 `be17385`。主仓库仅登记一个工作树，清单写入前工作区干净。清单提交号、提交后工作区和磁盘读数见[交付收据](../../../../../FYP-coordination/FINAL_DELIVERY_RECEIPT.json)。
- [第六次清盘](../../../../../FYP-coordination/SPACE_WAKE_RECEIPT_2026-12-05_06.json)回收 86 个目录，D 盘余量从 73.64 升至 96.53 GiB。空间维护休眠，自动跟进关闭。
- [协调台账](../../../../../FYP-coordination/WORKSTREAM_STATUS.md)记录早期清理误收的 1,550 字节维护目录及硬链接影响。
该目录有封存证据。受影响的旧中庭诊断程序缺少可复原的原件，交付使用独立程序。[私有着色器恢复](../../build/runs/20261204-135413-ui276-room-splash-recovery-57fa54/post-recovery-verification.json)已逐项核对 644 份原始摘要和时间。
