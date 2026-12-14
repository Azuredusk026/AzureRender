# 引擎工程选题与证据

每个条目记录取舍、验证方法、源码和证据。通过回归后补入提交号。
截图和录像使用本机相对路径。源码与测试可随仓库复核。
相关设计见[角色动画与第三人称控制](character-pipeline.md)。

## 技术文档

| 题目 | 架构决策与取舍 | 实验与索引 |
| --- | --- | --- |
| 房间运行文件的并行核验 | 批量解析普通目录，重复检查链接、元数据和文件摘要。版本工程按解析后的目录验证相对输入。 | `b4d7438` 的[启动说明](../acceptance/player-startup-performance.md)和[安装核验](../../build/runs/20261214-162051-controller-abc-review-a92e4b/checkC.log)覆盖 3,411 项资源。[串行](../../build/runs/20261214-162051-controller-abc-review-a92e4b/script-tests/unit0.log)和[并行](../../build/runs/20261214-162051-controller-abc-review-a92e4b/script-tests/unit1.log)各通过 38 项，再分别通过两项目录链接测试。调度 6836 整包通过。 |
| 自适应录制的配置与回退 | 通过 `AZURERENDER_RECORDING_MODE=auto` 启用自动录制。命令行禁用并行时强制串行。 | `a043ab6` 的[实测](../../build/runs/20261214-211201-performance-b23-optin-dcf899/verification.json)覆盖无任务、分队列与五六任务的派发边界。普通驱动下 28 项对照一致，131,072 条指令的稳定中位数由 1.6481 降至 0.4692 毫秒。 |
| 启动窗口交接与首写确认 | 从打开快捷方式前计时。交叉核对窗口句柄、进程、前台事件、引擎帧率和计时模式的持久化结果。 | 调度 6816 复开失焦，6819 误载同名模块。[调度 6820](../../build/runs/20261214-162051-controller-abc-review-a92e4b/c26-repeat.json)两轮首写分别为 21.973691、20.977856 秒，240 份前台采样及 20 次交互通过。[持杯姿态](../../build/runs/20261214-162051-controller-abc-review-a92e4b/c25pose.json)的 441 帧一致。 |
| 自动直录与二级命令的逐帧对照 | 将线程调度、录制时间、描述符绑定和整帧 CPU 时间分开核对。 | [三种模式](../../build/runs/20261214-162051-controller-abc-review-a92e4b/b22final.json)的 780 帧状态和像素摘要相同。自动与串行绑定 4,680 次，强制二级绑定 7,774 次。两轮交错对照中自动 CPU P95 分别高 0.2950 和低 1.4556 毫秒。 |
| 颜色附件数量与深度预填充 | 四个附件时验证预填充、遮挡和轮廓覆盖。五个附件时按片元常量与三顶点绘制识别单次合成，检查重复深度和间接绘制。 | 调度 6799 和[基线 6807](../../build/runs/20261214-162051-controller-abc-review-a92e4b/extra/base-check0.json)均重现两项失败。6814 将背景也计作合成。调度 6813、6817 与 6799 共同覆盖的[十六项回归](../../build/runs/20261214-162051-controller-abc-review-a92e4b/extra/combined.json)全部通过。 |
| 空缓存并发创建的适用范围 | 加载线程按片元程序分组，工作线程回收失败批次，预热入口按已有缓存逐条创建。 | `de031c9` 的[管线缓存说明](../runtime/pipeline-cache-checkpoints.md)与[十项测试](../../build/runs/20261214-192132-performance-b3-warm-guard-f0357b/retake/tests/suite.json)覆盖并发创建和失败回收。调度 6795 的[原生窗口事件](../../build/runs/20261214-192132-performance-b3-warm-guard-f0357b/clean-ac-front-native.json)显示前台保持 14.406 秒，首击时已失焦。 |
| 空缓存并行建管线与预热回退 | 将跟踪版和计时版分开链接，校验二进制标记、管线创建顺序与缓存命中。 | 调度 6777 两个目标共用链接响应文件。6785 的[独立重链](../../build/runs/20261214-192132-performance-b3-warm-guard-f0357b/clean/build.json)与[八组复核](../../build/runs/20261214-162051-controller-abc-review-a92e4b/b3clean-review.json)显示应用空缓存时建管线由 589.990 降至 346.498 毫秒，预热中位数为 151.736 与 152.568 毫秒。6784 与 6792 失焦，帧率上限为 24。 |
| 录制模式与分块成本 | 以命令执行时间判断是否启用二级命令，记录线程唤醒、描述符绑定与逐帧像素。 | [三模式复核](../../build/runs/20261214-162051-controller-abc-review-a92e4b/b21review.json)的 780 帧像素一致。自动模式每帧绑定六次。[重负载试验](../../build/runs/20261214-184421-performance-b21-record-3b1a8c/verification.json)的稳定中位数从 1.656 毫秒降到 0.5135 毫秒，64 块轻负载高出 0.0074 毫秒。 |
| 资源索引与启动首写 | 在同一进程交错核对目录快照与逐项查询，按正式入口的首次写盘判定启动时间。 | [调度 6751](../../build/runs/20261214-183438-room-c24-index-247406/handoff.json)首开 25.075759 秒。调度 6764 的首轮刷新用时增加 36.783 毫秒。[调度 6778](../../build/runs/20261214-190053-room-c25-refresh-f7b9fa/paired/report.json)核实 1,675 项索引，四对刷新总耗时由 4.835 秒降至 2.052 秒。 |
| 中庭同版静帧与交互验收 | 基于原生法线判定两侧设施的纹理方向。校验入口、项目清单、原生帧、成片和交互采样的摘要。 | `8f80c22` 的[交付记录](../acceptance/nr/evidence/2026-12-14/atrium-delivery-6769.json)、`07b9d8b` 的[法线记录](../acceptance/nr/evidence/2026-12-14/atrium-normal-direction.json)与[调度 6769](../../build/runs/20261214-162051-controller-abc-review-a92e4b/verify6769.log)给出全图 SSIM 0.901950181，接电回放 GPU 和 CPU P95 为 10.405 与 6.458 毫秒，电池回放两项超限。 |
| 材质布局与捕获版本 | 捕获夹具固定预期版本，离线测试分别与材质及相机声明核对。 | [版本测试](../../tools/test_render_capture_layout.py)核验材质版本 25、相机版本 3。调度 6740 与 6742 触发布局断言，6745 的两条路径共八份[捕获摘要](../../build/runs/20261214-162051-controller-abc-review-a92e4b/layout-6745.json)与独立夹具一致。 |
| 工程加载的首条日志 | 分开测量启动器、进程创建、资产索引和首击落盘。 | [启动链](../../build/runs/20261214-182055-room-c23-entry-c2e4b4/report.json)的首开和复开分别为 30.715 秒和 24.241 秒。单独带工程查询版本时，初次索引和已有快照的索引分别用时 5.014 秒和 2.873 秒。 |
| 房间解码的并发上限 | 网格与材质分别保留 16 和 32 个在途位置，交错读取首尾，按输入次序发布。 | [短测](../../build/runs/20261214-162051-controller-abc-review-a92e4b/c22review.json)节省 1.981 秒，峰值工作集增加 36.24 MiB。[调度 6719](../../build/runs/20261214-175628-room-c22-decode-5a642c/handoff.json)的首开与复开均超时，方案留在隔离目录。 |
| 运输箱轨迹与固定帧比对 | 根据原生可见包围盒校准轨迹高度，核验轨道速度和循环周期。合成前后分开核对倒影。 | `6519997` 的[八条轨道记录](../acceptance/nr/evidence/2026-12-14/atrium-canopy-reflection.json)覆盖 20 个实例，天窗 SSIM 为 0.859807，全图为 0.889879。 |
| 玻璃底色的预乘检查 | 逐像素验证原生颜色乘以透明度并取整的结果，分别测量五组亮带与底色的贡献。 | `196efaf` 的[透射记录](../acceptance/nr/evidence/2026-12-14/atrium-transmission.json)给出全图 SSIM 0.882968，玻璃框亮度偏差为 −19.42%。 |
| 房间资源与验证存档隔离 | 启动时校验资源相对位置和项目摘要，验证操作使用独立存档。首击计时包含启动器和写盘。 | `79d621e` 的[交错实测](../acceptance/player-startup-performance.md)中，候选首次和复开分别用时 35.301 秒和 26.807 秒，均超过 25 秒。 |
| 命令录制的任务规模 | 按执行顺序统计可并行阶段、分块数和最大批次，单列验证层开销。 | `59c061c` 的[交错回放](../runtime/playable-performance.md)中，三种模式的 780 帧像素摘要一致。按任务数选择录制方式的两轮 CPU P95 均超过 8 毫秒。 |
| 竖向标识的绘制归属 | 逐次核对可见性、反向深度和混合。两处标识对应同一事件的两个实例。 | `bed44f2` 的[重建记录](../acceptance/nr/evidence/2026-12-14/atrium-paired-signs.json)复核了七份文件。调度 6647 的全图 SSIM 为 0.8772803，交互首轮超限，复测通过。 |
| 右墙的双层材质 | 依据顶点色、两组纹理坐标及混合状态检查原生绘制。隐藏特效后逐像素复核资源共享。 | `0dfc40f` 的[右墙记录](../acceptance/nr/evidence/2026-12-14/atrium-wall-effect.json)给出全图 SSIM 0.8761554。调度 6636 的 780 帧状态与 6613 一致。 |
| 房间补光的影响范围 | 桌面采用投影补光，上方保留点光。利用影响盒的衰减区平滑过渡，分别核对前襟、脸颈和袖面。 | `1245f02` 的[实机取样](../runtime/local-light-shadows.md)测得袖面二阶差分均值 0.564。[衣层检查](../runtime/cloth-contact.md)覆盖 441 帧。 |
| 同关卡重开与网格指纹 | 用资源路径索引查找含依赖的指纹。重开时可配置复用已安装的变换。按完成帧核对提交与场景构建明细。 | `03fd4bb` 的[同机回放](../runtime/playable-performance.md)中，第 451 帧耗时 48.1097 毫秒。[配对复算](../../build/runs/20261214-162051-controller-abc-review-a92e4b/b1.json)确认六帧图像与 780 帧路线状态一致。 |
| 不透明表面的损失排名 | 用事件 8912 的深度分配窗口。多重命中单列，透明层和照明影响另验。 | `ff5ea2c` 的[前十项](../acceptance/nr/evidence/2026-12-14/atrium-surface-ranking.json)合计损失 0.058194。调度 6610 的全图 SSIM 为 0.8721554。两轮 CPU P95 分别为 10.3877 和 7.1074 毫秒。 |
| 中庭后墙反照率 | 按事件 8912 的深度筛选像素。用左半幅估计底色，在右半幅复核。等值底色保留局部误差。 | `78681f6` 的[表面试验](../acceptance/nr/evidence/2026-12-13/atrium-opaque-wall.json)在右半幅测得 SSIM 0.924187。[全图复算](../../build/runs/20261214-162051-controller-abc-review-a92e4b/baseline.json)为 0.871666，四区外占总损失的 58.74%。 |
| CPU 工作时间分段 | 六个分段与完成帧共用滚动窗口。按总工作时间排序，用相同的帧号复算各段的尾部均值。 | [中庭与公开场景复验](../runtime/playable-performance.md#分段复验记录)核对 780 帧状态与 8,201 帧滚动边界。重载帧耗时 82.2935 毫秒，构建场景帧占 54.7824 毫秒。 |
| 串行录制图形命令 | 保持相机、关卡与 19 个回放动作一致，核对静帧摘要及逐帧状态。 | `0c6a31d` 的[串行试验](../acceptance/nr/evidence/2026-12-13/atrium-phase-recording.json)保留全图 SSIM 0.8648444。GPU 和 CPU 工作时间 P95 分别为 11.237 和 6.415 毫秒。 |
| 运输轨道起始时间与固定机位 | 以空间包围盒拟合十组轨道的起始时间。复算固定投影全图损失和两轮交互计时。 | `cba5cfa` 的[静帧与计时](../acceptance/nr/evidence/2026-12-13/atrium-motion-phase.json)中，SSIM 为 0.8648444。CPU 工作时间 P95 为 8.0038 和 8.1950 毫秒。[离线复核](../../build/runs/20261214-151000-controller-phase-regression-0d5642/process.log)保留两轮超限记录。 |
| 袖口滑移与可见轮廓 | 按像素中心投射射线，核对连续包覆、折边厚度与开口位置。 | `ded2bcd` 的[射线检查](../../build/runs/20261214-133116-room-native-contacts-dacbc8/ray-entries.json)覆盖 73 帧的 222 个像素中心。滑移试验的原始边长平均绝对应变为 0.123103，高于 0.116609。 |
| 固定机位的均值、对比度与结构损失 | 按窗口中心划分互斥区域。用标准差之差和协方差分解结构相似度，分别复算高亮错位。 | [三组原图复核](../../../../../FYP-coordination/FINAL_LAUNCH/checks/3534.md)覆盖固定投影、背面剔除与折射坐标。固定投影全图损失为 0.156150，四区外占 0.093298。[交付验收](../../build/runs/20261214-150124-controller-paired-scores-b08c3c/process.log)核对九个入口和五部影片的 3,897 帧。 |
| 袖口接触形变的应变下界 | 对每条边独立放宽两端位移范围，计算原始边长允许的最小应变。 | `2685853` 的[八点局部试验](../runtime/cloth-contact.md#袖口局部形变与厚度)覆盖 441 帧和 474 条边。平均应变下界为 0.116633281，超过基线 0.116608698。结论限于该绑定与八点形变范围。 |
| 栏板折射坐标与遮挡深度 | 依照原生网格和纹理核对六块栏板的采样起点。按位移半径在深度图上搜索前景。 | `2084483` 的[同机位结果](../../docs/acceptance/nr/evidence/2026-12-13/atrium-glass-uv.json)中，两侧高亮错位从 971 降至 946 个像素。全图 SSIM 降至 0.843680，正式配置保持原值。 |
| 袖口原始边长与分层净距 | 按同一套原始边长计算应变。逐帧检查外层三角形与人体的最短距离。 | `70101a7` 的绑定试验在 181 帧新增自交。441 帧的平均绝对应变均超出基线。[六面复核](../../build/runs/20261214-145102-controller-sleeve-clearance-b86b84/evidence.json)显示，保留 37.5% 的接触形变时，六面均无横交，仍有 162 帧的净距小于 1 毫米。[复算脚本](../../build/runs/20261214-145102-controller-sleeve-clearance-b86b84/check.py)记录了取样范围与输入摘要。 |
| 袖口开口与动作修正范围 | 先核对绑定姿态的开口周长和腕部截面，再按帧检查衣层交线、应变和接缝。 | `3d3742d`。[截面复验](../runtime/cloth-contact.md#袖口截面检查)中，441 帧袖口周长都小于腕部截面周长。固定身体试验的平均绝对应变由 0.116609 增至 0.117676，候选已隔离。 |
| 玻璃前后表面与重复混合 | 用相机射线核对同一玻璃实例的前后表面。按原生八次折射绘制的光栅状态测试背面剔除。 | `1537261` 的[几何核验](../acceptance/nr/evidence/2026-12-13/atrium-glass-shells.json)覆盖 11 个实例。`cf5e1d0` 的[同机位对照](../acceptance/nr/evidence/2026-12-13/atrium-glass-facing.json)中，全图 SSIM 从 0.8438504 升至 0.8441692。玻璃仍偏暗 27.52%。两侧高亮错位减少 7 个像素，整片玻璃的错位增加 7 个像素。 |
| 肩领边接触与接缝邻面 | 离线求解同时约束两条边，纳入焊接接缝的相邻三角形。每条轨迹均用两套模型复算，按动作时刻配对。 | `41a5cbe`。[两条轨迹](../runtime/cloth-contact.md#肩领边接触复验)在 3.90 秒的肩领交线分别缩短 69.01% 和 68.67%。两组各 441 帧，每帧的身体和内衫相交对数均低于点面组。袖口仍有 11.99 像素交线。 |
| 衣层接触与动作复验 | [离线衣片求解器](../runtime/cloth-contact.md)以固定三角形支撑活动点。修正量投影到既有形变轨道，按同一骨骼轨迹复核。 | `417a64e`。[441 帧复算](../../build/runs/20261214-133116-room-native-contacts-dacbc8/verified-check.json)显示外套自交减少 1,281 对次，身体与内衫相交分别减少 534 和 142 对次。实机轨迹在 3.90 秒的肩领交线为 41.69 像素。独立启动的最大单步位移仍相差 0.00428 毫米。 |
| 局部投影的姿态对照 | 以关投影与开投影的 RGB 均值差衡量遮挡。固定补光设置和机位，在去杯后的两种姿态下按相机射线归类接收面。 | `a937536`。[调度 6570](../runtime/local-light-shadows.md#接收面与条纹)两次各测得 1,103 个差值大于 3 的像素。桌面占 1,076 个，键盘占 25 个，另有两个未归类。调度 6571 的[441 帧道具核验](../../build/runs/20261214-133116-room-native-contacts-dacbc8/entry-filtered/trace-summary.json)无错配，杯底间隙待侧视验证。 |
| 管线缓存分段预热 | 预热进程在图形与计算管线创建之间取得写锁。仅当驱动未确认命中且已到间隔时才尝试保存。 | `e6657c1`。[中断复验](../../build/runs/20261214-133729-controller-warm-checkpoint-821a87/checkpoint-verification.json)读回 9,850 字节，命中后零写入。调度 6556 的第二次启动命中全部 56 次请求，公开场景逐像素一致。调度 6566 的室内预热在退出前保存三次。[分段预热](../runtime/pipeline-cache-checkpoints.md)说明八秒间隔与适用范围。 |
| 逐灯透视阴影 | 聚光灯使用独立透视矩阵与逐帧蒙皮位置。对象与聚光灯共享深度图集，采样限制在各自页内。 | `650984b`。[公开遮挡场景](../runtime/local-light-shadows.md)通过四项回归。左右样本亮度在有阴影时为零，无遮挡时为 131.98。室内 441 帧记录用于道具切换验收。 |
| 反射可信度与边缘混色 | [两条采样路径](../runtime/projected-screen-reflection.md#不同分辨率下的反射合成)共用双线性采样函数。颜色和命中可信度分别插值。 | `7ec1844`。调度 6475 的 730 份着色器与 6476 的中央机位静帧均匹配基线。预乘可信度实验通过 22 组投影场景，中央反射仍偏暗 17.71%。[实验收据](../../build/runs/20261214-052521-controller-ssr-fca068/evidence.json)记录全图 SSIM 为 0.843820，采用值为 0.843850。 |
| 混合关卡的网格预读 | 角色预载后，工作线程仍能并行读取静态网格。主线程按资源顺序绑定材质，读失败的网格在原位置重试。 | `1190b54`。[同版单帧实测](../runtime/playable-performance.md#初始关卡网格准备)覆盖 373 个附加网格。场景准备从 38.49 秒降至 17.53 秒，原图摘要相同。780 帧交互回放 GPU 与 CPU 工作时间 P95 为 9.592 和 5.909 毫秒。 |
| 固定投影与栏板高亮 | 按捕获常量将位移与径向色散合并采样。投影和雾场保持匹配，交互相机使用零位移。 | `581f942`。[采样验证](../runtime/lens-dispersion.md#固定投影的采样位移)与[同机位对照](../../build/runs/20261214-043916-controller-refraction-0d9a1f/index.html)显示全图 SSIM 从 0.838864 升至 0.843850。两侧高亮错位从 1,099 个像素降至 971 个。四倍多重采样为 0.838540，错位 1,040 个。 |
| 玻璃前景漏色与资源绑定 | 折射逐纹素检查深度，仅对有效样本重新归一化。按事件逐项核对几何、材质和实例，分别记录缺口。 | `69baa77`、`9e9c2af`。[前景遮挡测试](../runtime/scene-color-refraction.md)的蓝通道从 180 回到 60。[绑定记录](../acceptance/nr/evidence/2026-12-13/atrium-effect-bindings.json)覆盖 1,021 个事件。右墙缺少顶点采样与几何变换，警示图案缺少双实例变换。 |
| 玻璃透射的双端点校准 | 对同机位线性亮度按端点均值归一化。使用加权中位数估计参数，分块留出像素检查误差。 | [透射校准](../runtime/transmission-calibration.md)用 41,259 个像素拟合，另留出 44,471 个。调度 6430 的玻璃偏暗 20.93%，两侧高亮错位共 1,171 个像素。玻璃 SSIM 为 0.602692，联合预览保留原参数。 |
| 右墙特效与透射分层 | 材质分量采用关雾视图。调色前合成保留场景雾。把原生逐事件亮度与分区中位数、均值分别核对。 | `b6b281b`、`6cc3f9b`、`9eac325`。[事件 9869](../acceptance/nr/atrium-render-handoff.md#右墙与警示图案)改变右墙 50.69% 的像素。事件 10942 仅改变玻璃区内的 701 个警示图案像素。[绑定核验](../acceptance/nr/evidence/2026-12-13/atrium-effect-bindings.json)记录纹理层级、实例和顶点采样缺口。 |
| 主辅视图色散与顶板材质 | [镜头色散](../runtime/lens-dispersion.md)以两项径向系数控制绿蓝通道。顶板材质使用两个采样点拟合线性底色，另取两点复核。 | `d82eb10`、`43535b5`。[同机位比较](../../../../../FYP-coordination/FINAL_LAUNCH/checks/atrium-3534/index.html)的联合配置 SSIM 为 0.838858，天窗偏亮 11.66%。[误差分解](../../../../../FYP-coordination/FINAL_LAUNCH/checks/3534.md)记录四区外的结构损失。全图目标为 0.90。 |
| 中庭联合配置的交互验证 | 同一播放器先验证开关色散的轨迹，再验证顶板材质。逐帧核对重载、遮挡与角色位置。 | [交互报告](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_final_report.md)记录调度 6422 的 780 帧。GPU 与 CPU 工作时间 P95 为 9.437 和 5.387 毫秒。同版轨迹摘要相同。跨版本避障有 10 帧差异。玻璃偏暗 31.42%，左右白边仍有 719 和 380 个像素错位。 |
| 双视图材质复用与首次启动 | 主视图解码 97 份物理材质，辅助视图新增零份。启动器核对设备、驱动、着色器和工程摘要，仅在全新目录安装管线缓存。 | `23ca522`、`6d99ddb`。[前台实测](../acceptance/player-startup-performance.md#正式快捷方式的自动预热)中，首次自动预热为 23.681 秒，第二次为 22.593 秒。两次各 564 次请求全部命中。预先安装与热开对照为 20.735 和 20.421 秒。冷建为 83.631 秒。 |
| 全身逐灯色阶与衣袖验收 | 皮肤共享色阶，衣物独立分色。按逐灯结果核对脸颈连续性，再按动作帧检查衣袖翻面与穿椅。 | `6a5527c`、`72dcb4b`。[持杯画面](../../../../../FYP-coordination/FINAL_LAUNCH/demos/02_congyin_room_hud.png)对应[夜间实测](../acceptance/npr-room/night-room-rendering.md)。颈部最大跳变为 1.33 色阶。441 帧衣袖和衣摆穿椅计数为零，肘部仍有轻微折线。 |
| 固定机位的结构误差分解 | 按窗口中心归区，将全图损失分为均值项和对比度与结构项。后者保留局部均值相似度权重。 | `0607a58`。[原帧复算](../../../../../FYP-coordination/FINAL_LAUNCH/checks/3534.md)得到全图 0.811773。天窗、玻璃、右墙和中央反射合计损失 0.072121。四区外的对比度与结构损失为 0.105227。 |
| 四项标杆交付核验 | 分别校验启动目标、运行资源、成片和报告。按完整摘要区分历史副本与独立版本。 | [本机总览](../../../../../FYP-coordination/FINAL_LAUNCH/DELIVERY_INDEX.md)列出九个入口和论文校样。[历史影片](../../../../../FYP-coordination/FINAL_LAUNCH/demos/archive/20261214/README.md)中三部与正式片相同，三部为独立版本。根目录五部影片共 3,897 帧，逐帧解码通过。 |
| 安装预热与空缓存冷建 | 预热文件按设备、驱动、程序、着色器和资源指纹核验。窗口激活后核对系统前台进程，首次点击时复核引擎帧率上限。每次启动测十次点击和存档恢复。 | `f5eafb3`。[首次使用与热开](../acceptance/player-startup-performance.md#正式入口与安装预热)分别为 20.735 和 20.421 秒。空缓存启动为 83.631 秒，主视图管线阶段耗时 54.097 秒，超出 25 秒目标。 |
| 房间实录与入口版本 | 八段实录逐段核对播放器、工程锁和关卡摘要。十四次选段组成实录。入口、影片、报告和两张预览图按摘要成组回退。 | `f5eafb3`。[发布与回退](../../tools/npr_room/recording-review.md#本机发布与回退)保留原件和发布版。[成片](../../../../../FYP-coordination/FINAL_LAUNCH/demos/02_congyin_room_1to1_report.md)共 1,419 帧，持杯界面与第 300 帧逐像素一致。开关窗段的 470 帧按每秒 24 帧重编。 |
| 反射权重与玻璃分组透射 | 投影反射强度为 0.5，探针强度为 1。按原材质分组保持透射亮度比例，两组分别取 0.450 和 0.401。 | `0607a58`。[全图和八区复核](../acceptance/nr/atrium-render-handoff.md#反射与透射校准)中，结构相似度由 0.8033 升至 0.8118，平均绝对误差由 14.33 降至 13.57。灯柱带偏低 7.63%，玻璃偏低 30.42%。右墙由偏低 26.16% 扩大至偏低 30.12%。[正式入口](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_final_report.md)对应的交互路线 GPU P95 为 9.42 毫秒，CPU P95 为 6.71 毫秒。 |
| 海岸浅水耦合与退水 | 底床深度控制波高与浅滩透色。坡岸的短浪和涌浪使用相同的传播相位，水膜保留往返流动。以间隔三帧的光流核对岸线法向上的表观运动。 | `a00dd7c`、`9e83810`、`507b23f`。[五镜实测](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/dusk/final-local.json)在两片水域各取 109 对画面。外侧与内侧的向岸纹理占比分别为 79.3% 和 69.8%。 |
| 日面遮挡与夜空 | 按可见日面面积连续计算透射，云底与海面反射共用天空辐亮度。按视线方向分布星点，并计入地平线消光。 | `26c47b0`。[五镜成片](../../../../../FYP-coordination/FINAL_LAUNCH/demos/03_ocean_sky_showcase_report.md)中日轮峰值的最大帧间变化为 13 色阶。暮光测得 148 个星点。[远海与浮标计时](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/dusk-proof/performance.json)各取 480 帧，GPU P95 为 6.57 和 6.95 毫秒。[03 冻结清单](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/dusk/freeze-03.json)记录五个入口和 1,397 项文件摘要。 |
| 足底生产代码与接触复现 | 以 `32ecb87` 的七个文件为基线，统计足底专用生产源码的非空行。Jolt 查询支撑面，ozz 求解膝踝。鞋底网格量测归入金标工具。 | `28e9360`。[文件清单](core-3c-anim-purification.md#足底生产范围)计 1,597 行和 676 行，净减 921 行。冻结入口与录片播放器分别构建。[信使](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_report.md)与[学徒](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_apprentice_report.md)共 1,412 个鞋底样本逐项匹配。最低净距分别为 +0.998 和 +0.903 毫米。 |
| 骨骼片段归档精度 | 旋转量化的零点落在两个码值之间。高精度片段按单精度原生轨道存储，导出前重读归档并复核模型空间矩阵。播放器使用 glTF 动画和共享骨架。 | `cd7e578`。[导出工具](../../tools/animation/README.md#导出与复核)以 `.ozztracks` 作为正式片段格式。[三套模型共 24 个片段](../../build/runs/20261214-021248-controller-final-acceptance-83181d/core-audit.json)最大误差为 0.00000623，低于 0.00001。兼容格式执行相同门槛。 |
| 持杯时的颈部与袖口 | 固定 1280 × 720 主机位，按动作阶段对照用户截图。颈部取横坐标 772 至 791、纵坐标 323 至 345。逐行求各通道均值，取相邻行最大绝对差。 | `c59a221`、`fb29d09`。[颈部复算](../../build/runs/20261214-021248-controller-final-acceptance-83181d/neck.json)中，19:19 截图为 22.55 色阶，6324 实拍为 1.75 色阶。[441 帧复验](../acceptance/npr-room/night-room-rendering.md#持杯实拍与衣层复验)未见几何翻面、穿椅或开缝。冷色阴影、肘部折线和层间相交仍可见或可测。 |
| 中庭反射与分区偏差 | 同时检查全幅结构相似度、平均绝对误差和关键反射区域的线性亮度。固定角色路线核对帧时。 | `7530f99`、`bd426f4`。[综合配置](../acceptance/nr/atrium-render-handoff.md#综合配置与画面边界)的相似度由 0.8033 升至 0.8091。平均绝对误差由 14.33 增至 14.68，灯柱带偏亮 21.66%。[780 帧回放](../acceptance/nr/atrium-render-handoff.md#综合配置交互性能)的 GPU 和 CPU 帧时第 95 百分位为 9.42 和 6.48 毫秒。 |
| 晨浪的白沫面积 | 用同一机位的无沫画面扣除浪脊反光。晨浪与远海共用 1.75 米浪高和破碎阈值，比较整段白沫影响的画面面积。 | `8c2c653`。[确认机位](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/opening/cameras.json)高 3.38 米，垂直视场角为 40°。第 25 帧起的[晨浪测量](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/opening/review.json)均值为 14.51%，标准差为 2.45 个百分点。 |
| 日轮与云层的局部亮度 | 在固定机位逐帧比较 16 × 16 像素区块的平均灰度。逐行灰度扣除天空均值后，再测横带的帧间变化。 | [调度 6313](../../build/runs/20261213-233456-controller-integration-dec13-e52591/sunset-tile.json)核对两段各 339 帧的画面。发布版和 6305 样片的日落区块峰值分别为 43.27 和 9.38 色阶。行均值残差的变化峰值分别为 1.74 和 0.53 色阶。 |
| 逐灯分色与指节明暗 | 皮肤与衣物各用一张色阶表。分别计算每盏灯的明暗分区，再合成前臂与衣袖的受光。 | `f9457ca`。[同机位实测](../acceptance/npr-room/night-room-rendering.md#逐灯卡通分色)中，合光分色和逐灯分色的前臂绿色通道标准差分别为 0.59 和 10.31。指节可辨，颈下偏冷，肘部折线仍明显。 |
| 房间启动与首次交互 | 固定播放器版本，分别核对工程指纹、窗口焦点与测试存档。关卡提交和首次交互独立计时。 | `7a7eb7c`、`b624a1d`。[合并候选](../acceptance/player-startup-performance.md#合并候选的启动与输入)两次后台交互用时为 29.89 和 24.42 秒。[逐灯分色版](../acceptance/player-startup-performance.md#逐灯色阶与启动优化的组合验证)在空应用管线缓存下用时 37.624 秒到达关卡提交。前台 25 秒目标待验。 |
| 五镜构图和叠化 | 晨浪和远海沿用相同海况，用同一机位开关破碎白沫，分离浪脊反光。海岸保留斜俯视角，日落与暮光共用一个连续片段。 | `8c2c653`。[五镜验片](../../tests/ocean/sky-edit.md)覆盖 1,440 帧。前四镜的起始原帧与样张逐像素一致。四次叠化各 18 帧，[原片对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/approved/five-audit.json)最大误差为 2.16 色阶。 |
| 图形管线的驱动耗时 | 同步加载分别记录图形管线、运动初始化和场景状态。用驱动反馈和线程 CPU 时间区分缓存未命中时的计算和等待。 | `0cd19b6`。[分段实测](../acceptance/nr/atrium-render-handoff.md#场景加载诊断)中，42 次慢调用共耗时 77.08 秒，线程 CPU 时间为 75.69 秒。两次整场分量采集各命中 556 次。`75cd212` 的[配套着色器](../acceptance/nr/atrium-render-handoff.md#配套着色器默认画面)预热后全部命中 567 次。默认画面与第 3534 帧基线逐像素一致。 |
| 右墙亮暗面的遮蔽响应 | 固定第 3534 帧机位，对照相邻亮暗面的间接辐照度和材质遮蔽。缺省的遮蔽系数为一。 | `0cd19b6`。[完整右墙视图](../acceptance/nr/atrium-render-handoff.md#完整右墙视图)的 175,740 个像素遮蔽系数均为一。第一对亮面的入射光低于暗面。直接光与材质响应仍需分开核验。 |
| 跨衣片邻域和内衬 | 按缝合拓扑划分衣片，固定关节矩阵，分别统计新增相交和延续相交。隔离跨片连接后，部分区域出现新的相交。 | `c79359d`。[邻域隔离试验](../acceptance/npr-room/night-room-rendering.md#衣片邻域与自相交)的整袖自相交累计为 113,995 对次，超过基线的 113,064 对次。层间约束需核对内衬配对和静止距离。 |
| 衣料几何与受光法线 | 变形后按三角形内角加权重建法线，再逆变换到形态空间。按三角面投影面积与法线点积分开判定几何翻面和明暗异常。 | `9dff149`。[持杯法线](../acceptance/npr-room/night-room-rendering.md#弯曲后的衣料法线)中，第 521 号面反向帧数从 192 降至零。整袖 441 帧仍有 1,873 次反向。 |
| 衣片约束与可见交线 | 按骨骼权重限制衣片位移，分别测量主机位的跨层交线与衣袖全网格自相交。 | `b4e4f76`。[衣片边界](../acceptance/npr-room/night-room-rendering.md#衣片边界约束)的交线均长从 15.52 降到 0.67 像素。整袖自相交从 113,064 增至 115,164 对次。该配置保留作诊断。 |
| 完整材质与参数覆盖 | 两个视图按材质路径、指纹和贴图绑定复用完整材质。依赖源材质的参数覆盖按各自网格解析。核对输入写盘与存档恢复。 | `23ca522`、`cd07e58`。[前台配对](../acceptance/player-startup-performance.md#pbr-复用实机配对)中，两次启动耗时分别为 27.018 和 26.132 秒。独立渲染候选在空应用缓存下用时 37.286 秒。 |
| 鞋尖轮廓与摆脚净距 | 转身时最低探针距鞋尖低点约 60 毫米。按趾关节局部坐标补齐轮廓，沿用 Jolt 接触查询与 ozz 腿链求解。 | `d9bf195`。[鞋尖支撑覆盖](core-3c-anim-purification.md#鞋尖支撑覆盖)记录 706 帧、1,412 个鞋底样本。学徒最小净距从 −0.479 毫米升至 +0.903 毫米。信使最低为 +0.998 毫米。 |
| 袖片与衣摆的分区接触 | 用关节轨迹确定各片布料的接触时段。按接缝、翻面、椅面穿插和边长分别检查。皮肤共用阴影表，衣物保留逐灯受光。 | `72dcb4b`、`7532798`。[衣料接触](../acceptance/npr-room/night-room-rendering.md#衣袖与衣摆的接触范围)覆盖 441 帧。袖片和衣摆原有 115 和 91 帧穿椅，校正后均为零。边长误差峰值为 102.60%，衣层分离仍待验证。 |
| 主辅视图的材质准备 | 将网格解码、材质准备和同步上传分别计时。相同网格可有多组材质绑定，像素复用须核对贴图用途与参数覆盖。 | `bcb8278`。[进房分段](../acceptance/player-startup-performance.md#进房阶段的重复工作与等待)覆盖五次启动。主视图准备 82 份材质配置，辅助视图新增零份。普通材质的 36 个贴图绑定涉及 14 组图像。 |
| 入射光和材质遮蔽 | 用独立视图读取环境遮蔽和材质响应前的间接辐照度。按曝光复原线性亮度，另核对默认画面的像素摘要。 | `b25e5c5`。[分量复验](../acceptance/nr/atrium-render-handoff.md#正式材质诊断视图)覆盖 728 个着色器变体。两个公开夹具的 18 组读数最大误差为 0.001524。局部夹具的四处右墙采样点遮蔽系数均为 1。 |
| 旋转量化与轨道校验 | 常规压缩的单位旋转夹具误差为 0.00004317。单精度轨道保留动态旋转键。归档读回后逐关节复核完整模型矩阵。 | `62596c4`。[高精度导出](../../tools/animation/README.md#精度与预算)覆盖三套角色的 24 个线性骨骼片段，最大误差为 0.00000623。[回归工具](../../tools/animation/test_ozz_bake.py)检查截断与等长篡改。 |
| 首次进房的耗时分布 | 两个空应用缓存目录使用同一播放器和工程。系统与驱动缓存保持自然状态。按首次索引、逻辑设备初始化和主视图创建分别计时。 | `0030d41`。[720p 启动复核](../acceptance/player-startup-performance.md#候选空管线缓存)中，两次启动分别用时 59.14 和 27.83 秒。首次索引相差 21.83 秒，主视图创建管线均少于 0.52 秒。 |
| 浪峰破碎与晨光透射 | 海面挤压决定白沫生成量。相同覆盖参数下，浪高和涌浪仍会影响破碎范围。云层透射率控制日轮与日冕。 | `cab9b42`。[白沫对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/matched/comparison.json)在五个时刻统计亮度变化。统一白沫参数后，晨浪的平均受影响面积为 4.91%。统一海况后为 19.41%，远海机位为 14.98%。 |
| 日轮遮挡与双景帧时 | 同机位检查云后日轮和相邻云层的亮度差，另用晴空核对日轮的亮区面积。 | `cab9b42`。[光学检查](../../tests/ocean/check_solar_occlusion.py)与[双景计时](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/swash/proof/performance.json)分项验收。1080p 各取末 480 帧，GPU P95 为 6.18 和 6.69 毫秒。 |
| 反射分辨率与亮度分布 | 固定相机和输入，分别检查灯柱本体、倒影和周边暗部。跨进程帧时按阴影和后处理负载核对。 | `b2910a1`。[反射分辨率对照](../acceptance/nr/atrium-render-handoff.md#反射缓冲分辨率)中，灯柱带偏差从 −41.54% 变为 −41.36%。全分辨率组比半分辨率复测组多用约 2.19 毫秒。 |
| 墙面分区与玻璃背景 | 分开测量标牌和暗墙。玻璃取相同机位的可见与隐藏两组，保留背景几何。 | `4d3f216`、`93059fd`。[标牌与暗墙](../acceptance/nr/atrium-render-handoff.md#右墙逐像素归因)偏差为 +1.54% 和 −29.57%。[玻璃区域](../acceptance/nr/atrium-render-handoff.md#玻璃与背景分离)隐藏玻璃后仍偏暗 16.48%。 |
| 接缝约束与衣层相交 | 按源轨道逐帧检查三角形有向面积。初始位置和当前姿态均重合的接缝顶点共享位移。翻面、面片相交和轮廓分别验收。 | `8e9a8af`。[持杯复验](../acceptance/npr-room/night-room-rendering.md#衣袖弯曲与接缝)共 441 帧。启用校正后，累计翻面从 14,507 次降至零。衣袖内部仍有 144,533 对次横穿，统计包含隐藏衣层。 |
| 资源索引的并发成本 | 读线程准备文件状态和指纹，主线程负责取消检查与索引发布。逐项核对标识、内容摘要和依赖。 | `c959162`。[索引复查](../acceptance/player-startup-performance.md#索引与管线缓存)覆盖 1,671 项。720p 热缓存下索引总耗时中位数从 4.285 秒降至 3.093 秒。峰值分配增加 15.34 MiB。 |
| 骨架与动作的归档精度 | 骨架绑定将源节点映射到关节。运动轨道按完整模型矩阵验收，保留动态旋转键，分别测量归档体积和误差。 | `8232c73`、`b1a34c2`、`d39f0a6`。[双角色骨架](core-3c-anim-purification.md#骨架归档)的最大误差低于 0.0000005。[独立轨道试验](core-3c-anim-purification.md#原生轨道精度)覆盖三角色共 24 个线性片段。最大误差为 0.00000623。 |
| 踏面边缘的支撑点 | Jolt 在鞋底标记的水平坐标查询踏面，竖向余量单独计入目标。ozz 求解关节姿态，测量工具复核鞋底顶点与边线。 | `95f0c35`。[踏面复验](core-3c-anim-purification.md#踏面接触复验)中，信使第 126 帧左鞋净距从候选的 −112.63 毫米升至 +4.43 毫米。学徒 490 帧的最小净距为 −0.48 毫米。 |
| 全身受光与衣料分层 | 脸和身体共用皮肤阴影表。衣物保留独立色阶。逐灯计算能保留台灯下的手指轮廓和前臂明暗。 | `6a5527c`。[持杯对照](../acceptance/npr-room/night-room-rendering.md#全身皮肤受光)中，颈部最大跳变由 28.67 降至 1.33 色阶。前臂绿色通道标准差为 10.9。 |
| 描述符与管线准备耗时 | 用线程耗时、缓存命中数和首帧结果定位加载阶段。日志间隔内最忙线程消耗了 24.30 秒 CPU 时间。 | `32ecb87`。[关闭反射复测](../acceptance/nr/atrium-render-handoff.md#关闭屏幕空间反射的加载诊断)记录描述符耗时 24.10 毫秒，后续管线任务耗时 25.64 秒。首次超时的原因待查。 |
| 骨链复验与帧时预算 | 角色运动轨迹、骨链和处理器成本分别检查。中庭 780 帧路线保留 15 条骨链。 | `0e90b4e`。[路线收据](../acceptance/nr/evidence/2026-12-13/atrium-route-check.json)中，480 帧的 GPU 和 CPU P95 分别为 10.40 和 12.35 毫秒。CPU 超过 8 毫秒的样本有 300 帧。 |
| 论文校样与答辩依据 | 按校样指纹定位表格和正文页码。先查配对区组，再解释平均耗时、尾部耗时和波动。 | `16149bc`、`17fddac`。[答辩索引](../../experiments/thesis/delivery/2026-12-13-proof/答辩索引.md)对应 62 页校样。复算覆盖 82 行表格数据和 27 处正文数值。 |
| 中庭反射与间接光的分区归因 | 固定帧 3534 的相机、曝光和取样边界。分区核对亮度，另记全幅相似度。辐照度乘 1.5 后，灯柱带误差从 −41.5% 收至 −9.5%，左侧地面升至 +46.7%。 | `7b7303e`、`19a3493`。[单变量诊断](../acceptance/nr/atrium-render-handoff.md)排除了镜像绑定错误。全幅结构相似度为 0.8033。[静态区域](../acceptance/nr/atrium-static.md#分区与测量)的目标为至少 0.95。 |
| 压缩采样与层级误差 | [离线转换器](../../tools/animation/AzureOzzBake.cpp)直接用 `AnimationBuilder` 构建片段。采样后逐关节比较模型矩阵，误差超过 0.00001 时拒绝写出。 | `a4b996f`。[三角色首段实测](core-3c-anim-purification.md#实施记录)中，信使与工装角色的最大绝对误差为 0.000937253，学徒为 0.000675237。局部量化与层级传播的各自贡献待测。 |
| 论文图表与测量范围 | 按稿件摘要核验图表和页码。30 个完整区组覆盖 90 次运行和 90,000 帧。第 31 至 40 组依赖实机补测。 | `051476b`、`b787303`。[稿件核验](../../experiments/thesis/delivery/2026-12-13-manuscript/verification.json)记录 10 幅图和 15 张表。[原始帧复算](../../experiments/thesis/evidence/2026-12-13-manuscript/README.md)核对第 4 章 82 行数据和正文 17 处数值。 |
| 实机录像的版本核验 | 录制时记录影片、播放器、工程清单和关卡的摘要。验收时独立核对运行版本，重压前后完整解码视频和音轨。 | `b567569`。[重压工具](../../tools/npr_room/recording-review.md)和[测试](../../tools/npr_room/test_repack_recording.py)覆盖来源错配、计数异常与输出保护。画面和声音同步另行复核。 |
| 近岸波高和退浪水膜 | 地形与水面共享坡向、坡度及弯曲参数。水深限制波高，湿沙带沿冲刷边界改变漫反射与粗糙度。适用范围为单一主坡向沙滩。 | `a00dd7c`。[岸线模型](../../projects/OceanCoast/shore-interface.md)及[直岸和弯岸检查](../../tests/ocean/check_beach_profile.py)覆盖 20,536 个三角形重心。水膜几何包络的最小覆盖余量为 16.78 毫米。 |
| 骨骼求值的单一入口 | Jolt 负责角色接触。统一图提交采样计划，ozz 负责姿态混合。压缩片段由离线工具验证模型矩阵误差。 | `9161648`、`966d023`、`a4b996f`。[评估与四项回归](core-3c-anim-purification.md)列出七个足底文件的 1,597 行基线。三角色首个片段均超过压缩误差限值。 |
| 渲染路径的配对实验 | 以同一区组的耗时比控制负载。按执行顺序分组时，手机上的中位数改变方向，负载分布也有差异。 | `2ccbdf6`、`43f5d48`、`2055a10`、`7588c10`。[顺序敏感性](../../experiments/thesis/evidence/2026-12-13-review/README.md)与[离线复核](../../experiments/thesis/delivery/2026-12-13/verification.json)覆盖 30 个完整区组。 |
| 屈膝方向与鞋底穿插 | 关闭足底后，关键帧膝关节位置保持一致。动作屈膝平面和支撑判定分别复核。 | [候选验收](core-3c-anim-purification.md#足底候选验收)覆盖信使 216 帧和学徒 490 帧。候选净减 911 行，信使第三阶出现穿插，补丁已隔离。 |
| 海天镜头与时域历史 | 每镜先运行四帧。固定机位之间以十八帧叠化过渡，淡入与淡出单独检查。 | `2160d1a`。[九镜校验](../../tests/ocean/check_sky_edit.py)与[解码记录](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/transport/final/verify.json)覆盖 1,440 帧。 |
| 人像阴影与发缘光 | 脸部曲线与头发材质可单独验证。对照拿杯动作和灯罩、纸面、桌板、杯身取样。 | `88bfb28`。[候选工具](../../tools/npr_room/room_portrait.py)及[夜景验收](../acceptance/npr-room/night-room-rendering.md)。 |
| 角色与相机的碰撞边界 | 角色原点可配置。Jolt 以脚底为基准，镜头按相对轨迹测量与胶囊轴段的连续净距。 | `966d023`、`7dd20b7`。[镜距判据](../runtime/third-person-animation.md)和[六组离线检查](../../tools/test_grounding_camera.py)。三个生产文件按非空行合计由 938 行减至 920 行。 |
| 渲染和姿态共用网格 | 按关卡快照共享网格。实例只保留当前绑定，场景切换后旧快照由使用者持有至释放。 | `ebc2922`。[启动与替换测试](../../tests/ProjectStartupTests.cpp)验证未重复访问磁盘和新旧实例隔离。 |
| 近岸浅水与迎浪碎沫 | 场景深度确定水面到底床的距离，缓坡和礁壁分别控制透色与泡沫。 | `0c1396f`。[海岸工程](../../projects/OceanCoast/shore-interface.md)、[近岸着色](../../shaders/features/ocean/ocean_shoreline.glsl)和[海天复测](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/transport/final/performance.json)。 |
| 云层步进与十字星芒 | 分层错开步进，按像素检查历史投影。星芒中心沿用日轮投影，按场景与云层遮挡衰减。 | `d756708`、`02d5c61`。[云层步进](../../shaders/features/volumetric_clouds/cloud_march.comp)、[日轮投影](../../src/render/features/atmosphere/SolarImage.hpp)和[同机复测](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/transport/support/performance.json)。 |
| 白沫输运与破碎 | 白沫沿水面物质坐标移动，在波面扩张时衰减。暮色受光单独复核。 | `e34b7ec`。[海面求解](../../shaders/features/ocean/ocean_fft.comp)与[两景实测](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/transport/foam/performance.json)。末 480 帧 GPU P95 为 7.24、7.55 毫秒，偏轴跳变 3.21 色阶。 |
| 双层云与云隙光 | 云影图记录太阳透射率。沿视线将采样点投回地面，积分直射与遮蔽。同帧云层参与海面反射。 | `fd6e304`。[光照与投影](../architecture/environment-features.md)、[云隙光对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/release/beams-pair.png)与[帧时](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/release/performance.json)。两景各取末 480 帧，GPU P95 为 7.30、7.93 毫秒。 |
| 暮夜辐照度与泡沫 | 透射通道携带日间环境光权重。几何表面保留光学透射率。星等同时控制星点半径和亮度。 | `fd6e304`。[日出](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/release/sunrise-pair.png)、[正午](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/release/noon-pair.png)和[暮色](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/release/dusk-pair.png)按同机位对照。 |
| 大型项目清单的启动核验 | 路径解析分批并行，校验按清单顺序进行。启动器与播放器分段计时。 | `829210e`。[六组配对与四次实测](../acceptance/player-startup-performance.md)核对 4,498 项。启动器配对节省中位数为 0.309 秒。任务 5954 的启动器用时 0.708 秒，播放器用时 26.298 秒。合计 27.006 秒，超出目标 2.006 秒。 |
| 中庭的固定相机与反射校准 | 固定原生镜头、调色表与曝光，分区评估投影反射。中央倒影平均色差降低 25.5%，玻璃与天窗仍偏离参考。 | `421139e`。[静帧校准](../acceptance/nr/atrium-static.md)、[同机位对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_static_3534.png)与[帧时](../acceptance/nr/evidence/2026-12-13/atrium-static-timings.csv)。 |
| 场景材质解码复用 | 缓存只覆盖一次场景快照。按路径、指纹和纹理映射识别画像。节点相关数据逐网格解析。局部生命周期简化热重载失效处理。 | `f55757a`。[缓存](../../src/assets/SceneMaterialCache.hpp)与[覆盖测试](../../tests/MaterialCoverageTests.cpp)。五场景首轮 CPU 准备 91.37 秒。独立实拍复用 157 次，准备 17.69 和 15.96 秒。场次与负载不同。 |
| 多源混合与打断连续性 | 保存当前样本权重，按归一化步态相位过渡。每次最多保留 32 个样本，优先保留目标。采样开销随活跃源增加。 | `88e7d87`。[动画图](../../src/animation/AnimationGraph.cpp)及[快速打断用例](../../tests/AnimationGraphTests.cpp)。连续打断 50 态，核对权重和、相位与动作事件。 |
| 人形重映射与足底约束 | 骨骼语义对应唯一层级路径。骨盆、双骨、视线和次级链按依赖顺序执行。 | `654f958`、`88e7d87`。[重映射契约](../../tools/humanoid_contract.py)、[信使骨架](../runtime/humanoid-assets.md)、[约束栈](../../src/animation/PosePostProcessStack.cpp)与[回归入口](../../tests/PosePostProcessTests.cpp)。关注过伸、坡面和瞬移复位。 |
| 运动与脚本参数的所有权 | 固定步产生速度和接地快照。绑定只接管同名同型输入，触发器由脚本提交。编辑器用默认值复验同一组矩阵。 | `88e7d87`、`2a62429`。[运动绑定](../../src/runtime/MovementAnimationBinding.hpp)、[脚本输入](../../tests/ScriptEntityTests.cpp)与[编辑器预览](../../tests/EditorWorkflowTests.cpp)。 |
| 近墙相机与角色淡出 | 安全距离受球扫结果限制。角色按该视角的镜距淡出，避免遮住镜头。按相同输入验证转向和贴墙恢复。 | `2a62429`。[镜头](../../src/runtime/ThirdPersonCamera.hpp)、[运动求解](../../src/runtime/physics/CharacterMotor.hpp)与[近身对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_before_after.png)。 |
| 多视图启动的材质准备 | 同一关卡的视图共用可复用画像和设备纹理。资源指纹、纹理映射和采样语义参与复用，网格相关参数逐个解释。 | `f5db3da`、`fa196a4`、`7b0c11c`。[启动剖析](scene-startup.md)。三档启动中位数为 36.79、37.17、35.56 秒。后续性能工作分别跟踪初始索引、主视图解码和首轮逐级图生成。 |
| 场景加载的并发与发布顺序 | 画像解码耗时不均。空闲线程领取独立任务，宿主按源序发布。网格失败保留当前关卡。 | `feb88d7`、`2c3d2ab`。[批量解码](../../src/assets/AssetDecodeBatch.hpp)与[启动剖析](scene-startup.md)。三档新进程中位数为 25.70、25.99、26.51 秒。九次均命中全部管线请求。 |
| 管线缓存与启动耗时 | 读入字节和实际命中次数分别统计。固定工程与存档种子，核实程序摘要、首个输入和存档回读。 | `cc37cd5`、`8c70d02`。[测量口径](../acceptance/player-startup-performance.md)及[统计工具](../../tools/report_player_startup.py)。 |
| 室内夜景的局部调色与共享材质 | 身体材质同时影响颈部和手掌。用配准画面约束肤色、发缘和桌灯，单独核对手掌区域。 | `4990033`、`ab636f3`。[取样与交接](../acceptance/npr-room/night-room-rendering.md)和[同机位对照](../../build/runs/20261212-180556-room-night-focus-0377b4/night-selected.html)。下颌阴影偏浅，发缘光带偏窄。 |
| 日轮和海面反射的光程一致性 | 近地平线光程受行星曲率和观测高度影响。日轮、云层和海面按同一球壳透射率表求值。 | `ba472b2`。[大气合成](../../shaders/features/atmosphere/atmosphere_composite.frag)、[日出基线](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/original/sunrise.png)与[日轮实测](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/atm/sunrise.png)。[八项回归](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/atm/regression.log)覆盖大气、云和海面。天空外观待审。 |
| 逐级图分区与像素复用 | 每级直接读取上一级输出。分区独立写入，透明覆盖按整数合并。 | `4b92389`。[三档与交错测量](scene-startup.md)记录生成耗时、整机波动与九组图像摘要。 |
| 太阳朝向的快照同步 | 太阳节点的世界朝向驱动大气和方向光。完整快照与缓存快照复用同一朝向计算。 | `4d050dc`。[运行契约](../../src/runtime/SunOrientation.hpp)、[昼夜样例](../../projects/OceanClouds/assets/solar-cycle.lua)与[回归记录](../../../../../FYP-coordination/FINAL_LAUNCH/demos/sky/orient/regression.log)。 |
| 中庭暗部层次与重载路径 | 材质环境色控制色偏，后侧补光恢复背面细节。场景挂载保持启动与重载路径一致。 | `1bda4ce`。[交互验收](../acceptance/nr/atrium-neutral.md)与[背面取样](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_lighting_back.png)。780 帧路线中计分 480 帧，GPU P95 为 10.29 毫秒。 |
| 快速打断与关节角速度 | 在相邻姿态中求有向局部角速度，区分姿态阶跃、速度折点与采样误差。 | `cb47fe7`。[原生回放](../../tools/animation_continuity/README.md)。合成骨架在 30、60、120 Hz 共回放 5,466 帧。60 Hz 起身打断时仍出现 177.38 度每秒的速度折点。 |

## 工程复盘

| 题目 | 根因与取舍 | 实验与索引 |
| --- | --- | --- |
| 水线白边与海沫频谱 | 模型浅色底裙和接触深度共同造成白圈。用关闭接触的同帧对照分离贡献。风丝、孔洞和微法线共用带多级渐远纹理的采样。 | 基线 `e94bfe4`、`078ab25`。[着色器](../../shaders/features/ocean/ocean_surface.frag)、[纹理生成](../../src/render/features/ocean/FoamTexture.hpp)、[三组对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/ocean403/baseline/contact-off.png)、[橡胶下缘法线折角](../../../../../FYP-coordination/FINAL_LAUNCH/demos/ocean403/baseline/keel.png)与[连续水线](../../../../../FYP-coordination/FINAL_LAUNCH/demos/ocean403/baseline/seam-sequence.png)。 |
| 椅子接触与衣摆垂坠 | 按实际骨架和三角面复查。开窗时后摆随躯干旋转，接触权重为零时仍会翘起。 | `c2ce516`、`da95f24`。[接触工具](../../tools/npr_room/room_seat_contact.py)、[垂坠对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/02_congyin_motion_comparison.png)与[实机回放](../../../../../FYP-coordination/FINAL_LAUNCH/demos/archive/20261214/02_congyin_motion.mp4)。 |
| 常态光照与表面分层 | 按同姿态区域分别测纸面、衣料、肤色、发带和灯罩。区分调色截断与几何遮挡。 | `e26b4bc`、`ab781ab`、`ed5326a`。[材质装配](../../tools/npr_room/room_relight.py)与[光照记录](../acceptance/npr-room/night-room-rendering.md)。 |
| 动作事件与道具归属 | 第零时刻事件和首个绘制帧相差一帧。按绘制帧核对桌面与手持物的可见性，记录打断期间被拒绝的输入和回座首个有效输入。 | `da95f24`。[输入契约](../acceptance/npr-room/room-seated-actions.md)与[420 帧打断记录](../acceptance/npr-room/evidence/2026-12-12/room-seated-actions.json)。 |
| 光源遮挡与桌面接触 | 圆盘光源多点采样，与接收面世界坐标和遮挡三角形求交。可独立显隐的物件保有各自的遮挡层。 | `4990033`。[生成工具](../../tools/npr_room/room_shadow_receiver.py)与[近处接触阴影](../acceptance/npr-room/night-room-rendering.md#桌面遮挡计算)。 |
| 分辨率、滚动与存档 | 布局缩放后对照滚动位置、命中区域和原始曲目编号。用新进程检验写盘结果。 | `5a58191`。[实机回放](../../tools/npr_room/room_ui_replay.py)、[三档验收](../acceptance/npr-room/room-interaction-review.md)与[界面对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/02_congyin_room_hud.png)。 |

## 作品集深度文章

| 题目 | 展示重点 | 证据 |
| --- | --- | --- |
| 可复用角色控制与物理 | 台阶足底落点、支撑面相对速度、镜臂避障、冲量与刚体翻动。 | `a132470`、`2a62429`。[系统说明](../runtime/reusable-3c-physics-module.md)、[同步双机位](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_camera.png)与[推箱](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_push.png)。 |
| 跳跃姿态与次级骨链 | 分别复核慢走受阻、起跳与滞空。用同帧画面核对马尾重心、衣摆垂坠和手臂轮廓。 | `f085e4c`。[同帧对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_motion.png)与[完整实拍](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics.mp4)。 |
| 独立骨架与随机打断 | 按固定种子切换混合空间目标，在不同帧率核对切换角速度与每帧采样次数。用独立骨骼层级验证人形语义契约。 | `9b7ab8b`、`f3ab70e`。[惯性化回归](../runtime/animation-inertialization.md)与[学徒实机](../../../../../FYP-coordination/FINAL_LAUNCH/demos/04_reusable_3c_physics_apprentice.mp4)。 |
| 自由镜头与逐视角雾体 | 固定视角捕获的雾体适用范围有限。独立取样拟合和验证，并同时保留贴栏压力测试。 | `09fbcfa`、`cd22b6f`、`93f2d2c`。[工具](../../tools/native_render/atrium_free_camera.py)、[雾效](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_atmosphere.png)与[路线数据](../acceptance/nr/evidence/2026-12-12/atrium-free-camera.json)。 |
| 深色衣料与玻璃折射 | 分开测量阴影漫反射、镜面和轮廓光。玻璃按相邻列亮线重心度量局部边缘。 | `7e2b9ab`。[材质配置](../../tools/native_render/atrium_material_profile.py)与[测量方法](../acceptance/nr/atrium-render-finish.md)。[灯柱和折射](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_glass_bloom.png)中亮线错位 P95 由 1.01 降至 0.51 像素。[背光袖口](../../../../../FYP-coordination/FINAL_LAUNCH/demos/01_endfield_cloth_comparison.png)保留暗部损失样本。 |

## 近浪泡孔拉伸复盘

[第十一版阶段片](../../../../../FYP-coordination/FINAL_LAUNCH/demos/ocean403/baseline/ocean-v11-preview.mp4)在第 163 至 168 帧出现成片同向拖长的泡孔。
从工程目录执行下列命令，核对前 300 帧。坐标原点为左上角，帧从零编号。

```powershell
$clip = '../../../FYP-coordination/FINAL_LAUNCH/demos/ocean403/baseline/ocean-v11-preview.mp4'
& build/reinstall-environment/venv/Scripts/python.exe -B tools/measure_texture_directionality.py $clip --roi 96 550 1728 512 --frames 300
```

[方向性工具](../../tools/measure_texture_directionality.py)对 64 像素见方的区域计算结构张量。
候选块的灰度标准差大于 10，且超过 36% 的像素灰度大于 155。
两个特征值之差与其和的比值大于 0.75 时记为方向集中。
共选中 2,812 块，其中 512 块方向集中。第 165 帧选中 53 块，24 块方向集中。
波峰、反光和透视同样会产生方向性。复验须同时看原速回放、同帧局部和入选块数，防止因泡沫整体变暗而低估拉伸。
[测试](../../tools/test_texture_directionality.py)覆盖水平与垂直条纹、棋盘、纯色、裁剪边界和短片缺帧。

投影网格边界与纹理形变通过独立通道验证。第 14 秒对照片段的持续方向集中块由 2,200 降至 488，第 46.5 秒对照片段由 2,904 降至 1,565。两段的纹理块总数均有保留。证据随 `734f6d2` 记录。[成片与同机位对照](../../../../../FYP-coordination/FINAL_LAUNCH/demos/03_ocean_sky_showcase_report.md)
