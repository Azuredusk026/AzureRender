# 中庭交互画质与角色运动

## 验收范围

项目采用本机授权素材和独立运行目录。
正式入口和已验收证据保持只读。
程序、输入和运行记录分别核对摘要。
每轮受影响项通过后单独提交。

原始交付见[中庭渲染交接](../acceptance/nr/atrium-render-handoff.md)。
主机位使用原生 3534 帧及对应机位。
该对照只衡量可见的场景区域。
角色、运动与其他机位分别记录观察结果。

| 阶段 | 引擎机制与项目输入 | 检查方法 |
| --- | --- | --- |
| M1 运动 | 实测步幅、触地相位和屈膝约束 | 骨骼矩阵、连续支撑漂移、屈膝峰值、急停与转身 |
| L1 间接光 | 动态光源、表面反射率和空间传播 | 独立光照夹具、遮挡、场景和角色响应 |
| R1 镜面 | 平面视图、裁剪和粗糙度采样 | 屏幕外几何、错误侧拒绝、镜头运动 |
| C1 角色 | 肤色、眼睛、头发、衣料和表情 | 正侧背光与近景，标注原始输入 |
| S1 表面 | 透射、天窗和高反差表面 | 材质来源、分区及区域外误差 |
| T1 运动画质 | 历史抗锯齿与反射稳定性 | 固定帧差、匀速移动、遮挡突变与重载 |
| Q1 联合验收 | 同版 1080p 交互与多机位 | 整场控制、图像、性能和卸载 |

## 核验条件

固定机位按有效区域 SSIM 0.95 核验。
关键区域亮度中位误差要求不超过 10%。
其他机位保留来源、相机参数和同版对照。
缺少对应原生帧的机位单列，避免交叉计算。

交互采用 18 灯、10 条运输轨道和串行录制。
每次回放 780 帧、19 个动作，保留 15 条弹簧链。
末 480 帧第 456 个顺序统计量作为 P95。
GPU 上限为 13.81 毫秒，CPU 上限为 8 毫秒。

独立夹具与项目回放共同覆盖通用机制。
新配置默认关闭，缺省项目保留原行为。
失败记录、来源摘要和恢复条件随证据保留。
同版回归通过后，独立交付候选方可进入复核。

## 正式交付

[Q1 联合验收](../acceptance/nr/atrium-motion-and-lighting.md#正式包联合验收)已完成，正式入口锁定单一安装包。
主机位 SSIM 为 0.951079，三区亮度误差绝对值均低于 10%。
调度 11162 的 GPU 与 CPU 工作 P95 为 12.4704 和 6.1702 毫秒。
两次 CPU 超限和一次 GPU 超限均保留逐帧数据。

调度 11171 核验本机交付入口、原版回退和影片。
后续使用归档证据复核本轮判定。
各阶段的诊断与待查项按原测量条件保留。

## 阶段记录

[S1 静态表面方向](../acceptance/nr/atrium-motion-and-lighting.md#静态表面方向)完成 14 份绑定的同版对照。
玻璃亮度、吊箱、主机位和移动画面的验收分别记录。

[S2 运输轨道](../acceptance/nr/atrium-motion-and-lighting.md#运输轨道和吊箱)完成十条轨道的法线核对和四个实例的网格复位。
主机位全图 SSIM 为 0.918057。中央反射和天窗亮度仍需复核。

[单轴法线复核](../acceptance/nr/atrium-motion-and-lighting.md#单轴变化占优的法线贴图)增加两张建筑贴图。
保留原枢轴并修正吊箱法线时，全图 SSIM 为 0.920368。

[玻璃坐标与透射](../acceptance/nr/atrium-motion-and-lighting.md#玻璃坐标与透射)完成八块面板的采样验证。
十条轨道组的玻璃 SSIM 为 0.816729，亮度偏低 23.77%。
后续按环境反射、背景透射和直接高光分别复核。

[视线与表情](../acceptance/nr/atrium-motion-and-lighting.md#角色视线与表情)通过独立动作和近景对照。
基础运动、下颌和嘴唇保持一致。全场景仍需联合验收。

[间接光与镜面接入](../acceptance/nr/atrium-motion-and-lighting.md#间接光与镜面的运行时接入)通过四组独立场景。
半透明来源、完全遮挡和反射距离均有同版对照。

[光照与反射来源](../acceptance/nr/atrium-motion-and-lighting.md#中庭的光照与反射来源)已按原网格生成。
首轮静帧对照完成，交互计时超限。

[角色材质](../acceptance/nr/atrium-motion-and-lighting.md#角色材质输入)完成主光与面部高光的分项验证。
三个机位均保留对照，原帧和独立机位分别验收。

[装载图像复用](../acceptance/nr/atrium-motion-and-lighting.md#装载期间的图像复用)通过容量和像素一致性检查。
单次开关对照未显示时间收益，默认关闭。

[T1 时域重建](../acceptance/nr/atrium-motion-and-lighting.md#时域重建的当前帧采样)通过八相位、静止和转向试验。
二次样条核降低帧间波动，同时降低局部梯度。

[采集写入队列](../acceptance/nr/atrium-motion-and-lighting.md#序列采集的并发写入)通过异常传播和逐帧摘要核对。

[S4 光照分量](../acceptance/nr/atrium-motion-and-lighting.md#地面反射与玻璃透射的输入分解)完成九组反射对照和透射复算。
全局强度与静态镜面扩展未达到联合门槛。

[S3b 折射和环境光](../acceptance/nr/atrium-motion-and-lighting.md#折射材质保留环境镜面光)完成两组同版对照。
玻璃亮度偏差为 −1.28%。全图 SSIM 为 0.925867。

[S5 涂层密度](../acceptance/nr/atrium-motion-and-lighting.md#涂层纹理的采样密度)完成地面与表面 19 的八组对照。
三项叠加的主机位 SSIM 为 0.932349。

[R3 角色镜像](../acceptance/nr/atrium-motion-and-lighting.md#角色镜像的几何核验)覆盖正面和侧面两组开关对照。
明显变化像素中，镜像胶囊的命中率分别为 73.4% 和 72.3%。

[L3 角色间接光](../acceptance/nr/atrium-motion-and-lighting.md#角色表面的动态间接光)按首帧骨架投影统计响应。
轮廓内部 60,021 个像素发生变化，通道差 P95 为一级。

[S3c 玻璃反射](../acceptance/nr/atrium-motion-and-lighting.md#玻璃的环境反射保留率)通过两种采样和两条资源绑定路径。
四组夹具共验证 20 帧。

[R4 倒影几何](../acceptance/nr/atrium-motion-and-lighting.md#倒影与原始蒙皮的空间对应)按真实蒙皮复算三个视角。
距倒影不超过一纹素的变化像素占 97.72% 至 98.20%。

[S7 后墙和天花](../acceptance/nr/atrium-motion-and-lighting.md#后墙涂层与天花光带)完成三次独立替换及组合对照。
全图 SSIM 为 0.934290，天窗和中央亮度仍需核验。

[Q1a 试玩入口](../acceptance/nr/atrium-motion-and-lighting.md#独立试玩入口)完成同版静帧、交互和独立启动检查。
后续材质与法线候选单独验收。

[P6a 项目依赖](../acceptance/nr/atrium-motion-and-lighting.md#试玩包的项目依赖)在两套场景配置中复算通过。
装配省去 551 个文件，启动读取量下降 24.7%。

[S6 天窗与平台](../acceptance/nr/atrium-motion-and-lighting.md#天窗弧架与玻璃后方平台)完成两处几何重建和四组固定机位复测。
同版对照的天窗亮度偏差降至 +7.77%。

[P4 索引材质容量](../acceptance/nr/atrium-motion-and-lighting.md#索引材质容量与布局复用)完成同播放器开关对照。
默认布局与预留 800 个材质槽的基准图摘要相同。

[P5 同帧姿态](../acceptance/nr/atrium-motion-and-lighting.md#同帧基础姿态复用)完成三套配置开关对照。
角色骨架轨迹与同版固定机位输出分别核对一致。

[Q1b 联合试玩](../acceptance/nr/atrium-motion-and-lighting.md#天窗与平台联合试玩)完成实际快捷方式和 36 帧复核。
同版主机位 SSIM 为 0.942352，780 帧双项 P95 通过。

[S9 上层墙体](../acceptance/nr/atrium-motion-and-lighting.md#上层墙体的两套纹理坐标)通过单项替换与两次装配对照。
表面 46 的全图损失降至 0.004177，金色标识仍待复查。

[地面法线解码](../acceptance/nr/atrium-motion-and-lighting.md#地面法线解码)通过。跟进透明反射源和射线尾部偏差。

[结构件材质与地面法线复核](../acceptance/nr/atrium-motion-and-lighting.md#结构件材质与地面法线复核)完成。主线保留三项，另两项供复测。

R5 的[首帧反射输入](../acceptance/nr/atrium-motion-and-lighting.md#首帧反射输入)已核对 25 个事件。17 个事件组合通过交互预算。窄条局部亮度仍需复验。

P7 的[单球遮挡计算](../acceptance/nr/atrium-motion-and-lighting.md#单球遮挡计算)已通过七种布局的逐帧复核。三次交互保留一次超限记录。

[M2 摆动脚预判](../acceptance/nr/atrium-motion-and-lighting.md#摆动脚预判)完成六组夹具对照和同版回放。默认路径保留原状态，开启后使用独立的动作摘要。

[半分辨率反射输入](../acceptance/nr/atrium-motion-and-lighting.md#半分辨率反射输入)已完成逐点复算。
原生深度、法线粗糙度和射线分档共 921,600 点一致。
后续以同版播放器验证实际反射信号。

[天窗发光边框与塔架反射](../acceptance/nr/atrium-motion-and-lighting.md#天窗发光边框与塔架反射)通过静帧和交互核验。
全图 SSIM 达到 0.947341。竖井中央亮度仍需分解。

[植株与发光环定位](../acceptance/nr/atrium-motion-and-lighting.md#植株与发光环定位)已核对两套发光输入。
调度 10488 和 10511 的全图 SSIM 为 0.947558，交互通过。

[上身转向与回正](../acceptance/nr/atrium-motion-and-lighting.md#上身转向与回正)通过 780 帧和 15 条弹簧链验证。
下身十个关节与关闭转向层时逐帧一致。

[分层动画的骨骼路径复用](../acceptance/nr/atrium-motion-and-lighting.md#分层动画的骨骼路径复用)完成同条件回放。
骨架重绑和运行期间更换遮罩均有独立用例。

[中庭光照与动作试玩](../acceptance/nr/atrium-motion-and-lighting.md#中庭光照与动作试玩)完成独立入口复验。
主机位 SSIM 为 0.947558，780 帧交互满足两项预算。
原生机位的 0.95 目标继续验收。

[场景主光的可见性](../acceptance/nr/atrium-motion-and-lighting.md#场景主光的可见性)完成原生读写复核。
中庭全图 SSIM 为 0.949321，右墙为 0.968117。
保留玻璃与中央反射回退记录，继续核对辐照采样。

[碰撞网格的独立载荷](../acceptance/nr/atrium-motion-and-lighting.md#碰撞网格的独立载荷)通过 6370 个三角形核对。
静帧文件与 780 帧状态一致，交互启动三段合计节省 9.05 秒。

[辐照采样与环境遮蔽](../acceptance/nr/atrium-motion-and-lighting.md#辐照采样与环境遮蔽)复核五次原生计算。
右墙亮度超限的法线偏移仅保留为诊断。
接触遮蔽采用独立的实时深度输入验证。

[动态间接光的遮挡复用](../acceptance/nr/atrium-motion-and-lighting.md#动态间接光的遮挡复用)覆盖六类输入。
三次反弹与多球遮挡的更新 P95 降至 5.153 毫秒。
保留两项轻负载回退记录，整场交互通过。

[眼睑与视线叠加](../acceptance/nr/atrium-motion-and-lighting.md#眼睑与视线叠加)通过双镜头和 780 帧验证。
原始闭眼控制与本地节奏分开记录，转向和步态保持一致。

[调色前的镜头衰减与细节恢复](../acceptance/nr/atrium-motion-and-lighting.md#调色前的镜头衰减与细节恢复)通过原生输入复算。
左右半幅的平均误差均小于 0.28 个灰阶。

[右墙面板的反照率输入](../acceptance/nr/atrium-motion-and-lighting.md#右墙面板的反照率输入)完成分区留验。
镜头组全图 SSIM 为 0.951414，右墙仍偏亮 11.69%。
保留基准组的局部误差回退。

[高亮提取与泛光合成](../acceptance/nr/atrium-motion-and-lighting.md#高亮提取与泛光合成)完成六级复算。
宽滤波的平均误差为 0.3084 个灰阶。
运行时验证保留逐级读回和默认路径对照。

[试玩控制器与供电校验](../acceptance/nr/atrium-motion-and-lighting.md#试玩控制器与供电校验)完成文件和回放复查。
眼睑控制器绑定归档脚本，跨供电状态的回放退出验收。

[地面标记的颜色与裁剪](../acceptance/nr/atrium-motion-and-lighting.md#地面标记的颜色与裁剪)完成同机位对照。
全图 SSIM 达到 0.953635，玻璃区域回退 0.000482。
原始纹理层级偏移进入独立验证。

[角色移动与眼睑实拍](../acceptance/nr/atrium-motion-and-lighting.md#角色移动与眼睑实拍)核对截图与回放帧号。
实机动作、眼睑控制与独立计时分栏复核。

[材质图像解码与像素准备](../acceptance/nr/atrium-motion-and-lighting.md#材质图像解码与像素准备)完成同帧和字节核验。
两项能力独立启用，保留单开像素准备时的超限记录。

[P14 纯色纹理压缩](../acceptance/nr/atrium-motion-and-lighting.md#纯色纹理的等值压缩)完成两组同帧对照。
实景材质像素逻辑用量各减少 1,296,034,992 字节。
眼睑回放核对独立控制器和 780 帧轨迹，保留两次中断记录。
