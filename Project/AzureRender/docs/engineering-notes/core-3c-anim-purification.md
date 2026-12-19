# Manny 的两条实机回放

同一个角色从台阶上跳下来，又在装卸区推动箱子。把两段录像放在一起看，可以分清哪些动作取决于地面，哪些动作取决于输入。

## 游乐场

![Manny 跑向台阶和门框](../../portfolio/images/gameplay/workshop_1920x1080.png)

[这条路线](../../projects/Core3CShowcase/replay/course.json)从台阶前出发。按住前进时，Jolt Physics 处理角色与台阶的接触，动画图根据速度选择走或跑，ozz-animation 采样骨骼姿态。离开高台后，起跳、腾空和落地分别使用独立片段。

回放共 766 帧。12 项输入覆盖六个状态和七个片段。最后一帧角色已经站稳。

## 装卸区

![Manny 在装卸区转身](../../portfolio/images/gameplay/loading_bay_1920x1080.png)

[装卸区输入](../../projects/Core3CShowcase/replay/loading-bay.json)让角色先往前推箱，跳跃后停住，再向两侧转身。记录第一帧和最后一帧的箱子位置，只取水平方向。30 千克的橙色箱子移动了 3.0728 米。

回放共 490 帧。10 项输入覆盖七个状态和八个片段。左右转身取自重新定时的步行动作，朝向由[项目脚本](../../projects/Core3CShowcase/assets/turn.lua)更新。

## 复验

[导入与回放命令](../../projects/Core3CShowcase/README.md)使用本机 UE5 第三人称模板和 AzurePlayer。两段录像按每秒 60 帧采集，输出尺寸为 1920 × 1080。逐帧报告里的脚本执行和画面提交错误均为零。

[采集摘要](../../portfolio/evidence/gameplay/manny.json)保存两段输入、播放器和成片的 SHA-256。[迁移记录](../history/2026-12-13-core-3c.md)保留早期骨架的接地测量与编码精度试验。每项测量只适用于对应的骨架和回放。
