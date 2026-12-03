# 窗景参照采集

> 状态为 P0 局部验收。窗景身份和现有参照图已锁定。

## Recovery 窗景

`WindowViewType` 定义编号 0 至 28 的 29 种窗景。
Recovery 的 `EveryWindowViewActivatesAndRenders` 隔离用例通过。
29 张 PNG 均为 2078 × 1169，每张的摘要唯一，按枚举编号和名称对账。
该记录覆盖窗景激活和现有画面参照。

## 窗景场景清单

`RoomScene` 的 `WindowViewService` 组件 24628 将 29 个编号逐一绑定到场景对象。
序列化层级包含 87 个静态网格渲染器、76 个粒子渲染器和四个蒙皮网格渲染器。
单独激活各分支的根后，启用的子项包含 66 个静态网格渲染器、50 个粒子渲染器和四个蒙皮网格渲染器。
清单保留分支根、层级状态、网格与各材质槽的原始引用。
运行切换、事件与粒子输出使用对应的原版和 Player 回放验收。

源场景清单位于本机私有目录的 `source-lock/window-scenes.json`，SHA-256 为 `0b3f980b6c9a4d200eea6788c11e8e4d4c734b5c32154e4f7d64ccbf45a38aaa`。

## 原版游戏采集

Steam 启动的原版游戏记录了 13 张画面。
采集配置为 1280 × 720、高画质和最高渲染比例。
现有文件保存为 JPEG，十二张的实际尺寸为 856 × 511，一张为 1707 × 912。
文件身份采用实际编码、尺寸和内容摘要。
固定条件的像素对照使用同步相机、时相和粒子条件的成对帧。

## 统一房间的海岸窗景

`examples/npr-room/project.azureproject` 的 Room 通过 `assets` 挂载加载窗体、天空、海岸图和雨幕。
按 **G** 在默认天空与海岸之间切换，同一时刻显示一个窗景。存档记录所选窗景的项目标识，启动房间时恢复该选项。
按 **F** 切换雨幕。窗景切换保留雨幕的显隐和动画进度。

Recovery 枚举的 `Cloudy` 为 14，对应场景数据中初始启用的基础时段。`LightRain`、`HeavyRain` 和 `ThunderRain` 分别为 6、7 和 8，对应独立天气效果。`Horizon` 为 28，场景根为 `Env_Horizon`，对应海面主题。环境操作见 `EnvironmentController`，显示状态恢复见 `WindowBehavior`。

统一工程的多云天空、海岸画面和晴雨输入采用项目自有资产与设置。自动验收记录窗景状态、独立雨幕时钟及项目存档。原版参照记录状态与层次。

[统一房间窗景 L1 收据](evidence/2026-12-03/room-unified-window-l1.json) 记录正式 Player 的窗景切换与存档写入，以及 Lua 夹具的恢复结果。

联合回放使用正式 Player 和同一测试档案。窗景按帧互斥。雨幕跨切换连续推进，间隔为 1/60 秒。冷重开直接恢复海岸，窗面采样的变化像素为 0。初次启动与补测重开的资源均在正常退出后归零。

笔记和待办在 1280 × 720 渲染区通过原生输入与重开恢复检查。调整窗口尺寸时，探针记录了 1921 × 1080 渲染区。1920 × 1080 和 1280 × 800 两档留待按逻辑尺寸与渲染尺寸分别复核。[统一房间联合 L2 收据](evidence/2026-12-03/room-unified-window-l2.json)

## 复验

在 AzureRender 根目录运行命令，输出写入受管任务中的新文件。

```powershell
python -B -m tools.npr_room.window_references --recovery $recovery --enum-source $windowViewTypeSource --output $windowReferences
python -B -m tools.npr_room.window_scene_inventory --source $unitySource --output $windowSceneInventory
```

清单位于本机私有目录的 `source-lock/window-references.json`，SHA-256 为 `454e116ec6bc9ff59eb75ce2c3aff49521bb41db5a702af4a635607a9e22347d`。

## 情人节甜点

原场景编号 22 对应 `ValentineSweets`。十个发射器分别绘制巧克力、甜甜圈、饼干与糖果，共使用七种网格和两套材质。组装入口 `tools.npr_room.sweets_window_room` 从锁定的场景读取发射位置、速率、寿命、尺寸和角速度，从私有目录装入原网格与贴图。房间按发射间隔分布初始粒子，从原范围抽取形状和姿态。

房间从环境菜单切换甜点窗景，以 `room-windows` 保存开关。原剧情标识为 `special_valentine2026_scenario_002`。取得剧情资格的存档可在活动结束后继续使用窗景。尚未取得资格的存档在截止后隐藏该菜单项，截止时间为 2026 年 2 月 28 日 23 时 59 分 59 秒。

[批次 2712](evidence/2026-11-25/sweets-window/verification.json)使用三个普通 Player。过期的新档隐藏入口。写有原剧情完成标识的档案可切换窗景，重开后恢复。窗框内开启时有 886 个像素变化，间隔 1.5 秒有 2,650 个像素变化，关闭后窗框区域逐像素恢复。剧情完成标识由测试档提供。

实际主树 Player 复验过期档、开启、动画、关闭与重开，并沿用批次 2688 的剧情资格和 1,000 点余额存档，完成开启与第二次启动恢复。五次卸载后资源归零。[主树回放收据](evidence/2026-11-25/sweets-window/main-window.json)

## 摩天轮

原场景编号 25 对应 `FerrisWheel`。环境菜单使用工时所得点数，购买价为 1,000 点。购买记录写入 `room-purchases`，单独的窗景开关写入 `room-windows`。已有购买记录可在重开后恢复首次显示；保存过开关的档案按所选状态恢复。

`tools.npr_room.ferris_window_room` 从场景中的动画控制器追溯到原片段 `anim_env_ferriswheel`，绑定轮体及 32 个吊舱。轮体每 600 秒转一圈，吊舱以相反角速度转动。房间使用原蒙皮网格、透明裁切阈值、底色和自发光贴图。按五秒间隔核对 3,993 个旋转采样，最大角度误差小于 0.000005°。

原版亮度控制器在白天与日落关闭自发光，在夜晚与多云开启。当前模型采用开启时的材质，按房间时段切换亮度待验。

[批次 2721](evidence/2026-11-25/ferris-window/verification.json)使用四个普通 Player 验证 999 点时无法购买，1,000 点可购买一次，两次冷重开分别恢复显示与隐藏。购买后右窗采样区域变化 6,300 个像素，旋转两秒后变化 6,910 个像素。原片段与模型旋转见[曲线采样](evidence/2026-11-25/ferris-window/curves.json)。

实际主树 Player 复验 999 与 1,000 点边界、购买、轮体运动、开关及冷重开。沿用批次 2688 的存档并保留甜点窗景后，购买记录仅有一笔，余额为零。购买提示音的发布包证据见独立制作项目。真实房间的购买操作和音频启动计数见[主树收据](evidence/2026-11-25/ferris-window/main-window.json)。
