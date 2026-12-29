# 帝江号中庭第三人称操控

## 工程入口

可玩工程使用莱万汀的蒙皮、运动混合图和中庭碰撞网格。
工程包含 1,680 个节点、374 份关卡资源和 14 个角色材质槽。
私有工程位于 `assets_private/physics-production/atrium`。
门架绘制节点通过 `azure.rigid-body` 引用挂载中的作者代理。制备控制工程时直接使用该关卡，源节点、父层级与网格引用随工程复制。

在引擎目录运行以下 PowerShell 命令。
将 `$run` 设为本工作树的受管任务目录。
生成器在新目录中复制项目入口和全部挂载资源。

```powershell
$source = 'assets_private/physics-production/atrium/playable.azureproject'
$project = "$run/production-project/playable.azureproject"
$materials = 'examples/endfield-atrium/production-materials'
$privateAssets = 'assets_private/laevat_skinned/production-assets'
$animationAssets = 'examples/endfield-atrium/production-animations'
if (!(Test-Path $project)) {
    python archive/run.py endfield_native/prepare_atrium_controls.py $source "$run/production-project" --material-source $materials --asset-source $privateAssets --asset-source $animationAssets
}
$player = python D:/Projects/FYP-coordination/tools/active_release.py player
& $player --project $project
```

点击游戏窗口捕获鼠标，移动鼠标环绕角色。
WASD 按镜头水平朝向移动，左 Shift 加速。
Esc 释放鼠标，R 重新进入中庭并恢复出生点。

## 角色与镜头参数

| 参数 | 取值 | 来源 |
| --- | --- | --- |
| 出生位置 | (0, 1.035, 9) 米 | 角色变换 |
| 步行、跑步速度 | 1.2、3 米/秒 | 角色速度与冲刺倍率 |
| 加速、制动 | 24、32 米/秒² | 角色组件缺省值 |
| 转身速度上限 | 540 度/秒 | 角色组件缺省值 |
| 胶囊半径、半高、中心偏移 | 0.3、0.6、0.9 米 | 角色碰撞组件 |
| 待机、步行、跑步片段 | 9、7、8 | 项目运动混合图 |
| 权重平滑时间 | 0.12 秒 | 项目运动混合图 |
| 跟随距离、肩位、目标高度 | 4、0.2、1.1 米 | 第三人称相机组件 |
| 环绕灵敏度 | 每输入单位 0.15 度 | 第三人称相机缺省值 |
| 镜头探测半径 | 0.2 米 | 第三人称相机缺省值 |

可玩关卡将参考镜头的 `azure.camera.enabled` 设为 `false`。
跟随组件以 `hero` 为目标，物理球扫决定实际镜距。
运行时插值得出渲染镜头的位置和目标。
源工程的参考镜头可继续用于同机位画面对照。

## 固定路线

路线使用 60 Hz 固定步长和 960×540 采集分辨率。
前 540 帧沿用联合路线的 13 项操作。
末段从出生点冲向正前方的栏杆，再后退停稳。

| 帧 | 输入与观察 |
| --- | --- |
| 0–249 | D 向右走，左 Shift 加速，松开后减速 |
| 250–359 | 停止、按 A 折返、失焦、恢复焦点 |
| 360–449 | 鼠标环绕，按 W 前进后停步 |
| 450–540 | R 重开，恢复原生待机 |
| 541–700 | W 与左 Shift 冲向栏杆，松开后观察接地 |
| 701–780 | S 后退，松开后停稳 |

实际采集通过共享 GPU 队列执行以下 Player 参数。
`$capture` 指向本次采集的新目录。

```powershell
$route = (Resolve-Path archive/endfield_native/atrium-control-route.json).Path
$capture = "$run/replay"
New-Item -Type Directory -Path $capture
& $player --project $project --width 960 --height 540 --fixed-frame-step `
    --capture-fps 60 --game-actions $route --runtime-report "$capture/runtime.json" `
    --capture-frames 780 --capture-dir "$capture/frames"
python archive/run.py endfield_native/verify_atrium_controls.py "$capture/runtime.json"
```

校验器要求报告按顺序包含第 1 至 780 帧，并执行 19 项输入。
首帧可用于初始化，其余每帧须对应一次固定模拟步。
帧号与模拟步数通过核对后，检查镜头、接地与动画状态。


## 回放验收

共用 Release 在中庭执行了 780 帧及 19 项输入。
出生点落稳后的坐标为 (0, 1.0324, 9) 米。
稳定步行和跑步速度分别为 1.2000 和 3.0000 米/秒。

步行段的镜头目标移动了 1.490 米。
环绕段镜头位置移动了 4.246 米。
转镜后，前进方向与镜头水平视线的余弦为 0.99875。
碰撞使镜距缩至 3.533 米，第 440 帧恢复至 3.975 米。

第 451 帧重新进入中庭，角色恢复片段 9 的接地待机。
正面冲栏时，角色停在 Z = 6.363 米，并持续接地。
后退停稳时，Z = 7.474 米。
前 540 帧的角色、动作、失焦和重开状态与历史记录逐帧一致。

公共庭院在同一 Player 中完成 540 帧和 12 项输入。
角色经过台阶和墙体，跳起 1.233 米后落地。
两个中庭进程退出时的缓冲和图像分配计数均为零。
实体键鼠的现场手感由操作者在普通入口复核。

[完整路线短片](../acceptance/nr/evidence/2026-11-26/atrium-controls/route.mp4) · [程序、项目、路线和运行收据](../acceptance/nr/evidence/2026-11-26/atrium-controls/results.json)

## 联合可玩入口

使用含完整中庭资产的工程作为输入，运行下列命令生成带校准物流箱的第三人称项目。

```powershell
python archive/run.py endfield_native/prepare_atrium_controls.py $source $output --material-source $materials --asset-source $privateAssets --asset-source $animationAssets --logistics-patch docs/acceptance/nr/evidence/2026-11-26/atrium-logistics-phase/environment.patch.json
& $player --project (Join-Path $output playable.azureproject)
```

主线共用 Release 在同一中庭项目完整回放 780 帧，核对跟随、环绕、冲栏、后退和物流动画重开相位。[主线回放](../acceptance/nr/evidence/2026-11-26/atrium-controls/main-joint.json)记录工程、原路线录像、实际输入及角色与场景逐帧核对结果。

`--material-source` 按项目挂载名称安装完整材质及其 `.azmeta` 侧车。联合工程的角色通过场景节点的 `materialSlots` 绑定材质集。
材质集声明[服饰三透明深度](../acceptance/nr/cloth03-production-depth.md)、[蒙皮发影前置深度](../acceptance/nr/laevat-skinned-hair-depth.md)、[体表底色](../acceptance/nr/laevat-body-native-base.md)和[眼周接收](../acceptance/nr/laevat-playable-eye-receiver.md)。
离线核对使用实际模型的命名节点、场景绑定和项目内的纹理。四份材质的解析结果一致，24 帧动画采样一致。
两次播放器构建的第 20 帧差异为 89 个像素，最大差量为 2 色阶，差量归因待定。
材质集的关卡、纹理绑定与真实画面见[联合验收收据](../acceptance/nr/evidence/2026-12-03/laevat-character-persistent-material-set.json)。
完整原生动作、近景关键帧和固定机位记录见[联合角色材质与原生动作验收](../acceptance/nr/laevat-character-materials-l2.md)。

`--asset-source` 可重复指定。每个来源根按项目挂载名组织资产及 `.azmeta` 侧车。同一目标路径的相同文件合并，内容冲突在工程发布前报告。
脸部材质通过纹理 UUID 读取私有九级 DDS。角色的 `azure.animator` 从 `assets:/joint-playable-speed-blend.json` 读取原生待机、走跑速度采样和混合时间。[脸部距离场预制层级](../acceptance/nr/laevat-face-mask-mips.md) · [联合动作验收](../acceptance/nr/laevat-character-materials-l2.md)

`--cloth-depth`、`--hair-shadow-depth` 和 `--body-base-color` 是兼容选项，各自选择对应的持久材质与侧车。历史字节复验按[封存批次与源文件](../acceptance/nr/laevat-character-materials-l2.md#历史字节复验)定位。

运动图与批次 3910 使用的资产逐字节一致。批次 3925 用实际角色及其 86 份依赖完成播放器工程校验。联合工程的全资产扫描在 115 秒时限内超时，完整场景运行沿用批次 3910 的 515 帧收据。[运动图与兼容选项收据](../acceptance/nr/evidence/2026-12-03/laevat-locomotion-and-material-sources.json)

## 后向通道地面

联合工程生成时可配置后向通道的中央碰撞面。
`$source` 指向已有的联合可玩工程入口。
`$output` 指向新工程目录。

```powershell
python -B archive/run.py endfield_native/prepare_atrium_controls.py $source $output --rear-floor
```

中央通行带使用静态盒体。
顶面高度为 0.8985 米，横向范围为 −1.2 至 1.2 米。
纵向范围为 33.8 至 43.55 米。
生成时核对地板资源和父级变换。

后向路线从出生点按住后退和冲刺，穿过接缝后停步。
[路线输入](../../archive/endfield_native/atrium-rear-floor-route.json)使用 60 Hz 定步，共 720 帧。
用 `verify_atrium_rear_floor.py` 检查 Player 运行报告。
验收覆盖下穿、自动重开和终点接地。

批次 3778 在 RTX 4060 上完成全部 720 帧。
中央通行带记录 186 帧，最低脚底高度为 0.8985 米。
下穿和自动重开均为零。
角色在 Z = 40.703 米接地停稳。
批次 3779 通过原有 780 帧联合路线。
跟随、环绕、冲栏、后退和主动重开均通过。

[回放收据](../acceptance/nr/evidence/2026-12-02/atrium-rear-floor/results.json) · [基线第 570 帧](../acceptance/nr/evidence/2026-12-02/atrium-rear-floor/baseline-frame-570.png) · [候选第 570 帧](../acceptance/nr/evidence/2026-12-02/atrium-rear-floor/candidate-frame-570.png)

## 后门廊墙体碰撞

联合工程生成时使用 `--rear-wall` 接入后门廊静态网格。该选项可与 `--rear-floor` 和 `--rail-contact` 一同使用。

```powershell
python -B archive/run.py endfield_native/prepare_atrium_controls.py $source $output --rear-floor --rail-contact --rear-wall
```

刚体引用现场已挂载的 3224 三角形墙体资源。根节点使用捕获坐标系换算后的变换，中央开口和门槛沿用网格轮廓。
[短路线输入](../../archive/endfield_native/atrium-rear-wall-route.json)以 60 Hz 定步回放 145 帧。墙面检测使用 X＝±5.25 米的迎面路线与 Z＝32.6913 米的迎面墙面。

RTX 批次 3838 记录到左侧胶囊越过可见墙面 1.150 米。批次 3839 中，RTX 左右两侧和 Intel 左侧的胶囊均在墙前 27.3 毫米接地停稳。RTX 短路线穿过中央开口，停在 Z＝33.462 米。
批次 3840 回放 720 帧原中央路线，角色在 Z＝40.624 米接地停稳，下穿地面及关卡重开均为零。

贴墙后退的三条墙面回放均在第 69 至 145 帧记录到镜头进入角色胶囊。联合操控的贴墙镜臂验收待通过。

[双设备收据](../acceptance/nr/evidence/2026-12-02/atrium-rear-wall/results.json) · [RTX 基线第 103 帧](../acceptance/nr/evidence/2026-12-02/atrium-rear-wall/rtx-baseline-frame-103.png) · [RTX 贴墙第 103 帧](../acceptance/nr/evidence/2026-12-02/atrium-rear-wall/rtx-wall-frame-103.png) · [Intel 贴墙第 103 帧](../acceptance/nr/evidence/2026-12-02/atrium-rear-wall/intel-wall-frame-103.png) · [中央通行第 570 帧](../acceptance/nr/evidence/2026-12-02/atrium-rear-wall/rtx-central-frame-570.png)

## 可达门架柱碰撞

标准关卡在门架绘制节点上装配网格刚体。
刚体引用项目挂载内的 138 面作者代理。
两侧各有 69 面，中央留出通道。
导入来源与关卡分别保存模型引用。
两者沿用关卡中门架的父层级。

```powershell
python -B archive/run.py endfield_native/prepare_atrium_controls.py $source $output
```

三条固定输入以 60 Hz 回放 145 帧。右侧和前缘路线从现有地面起步，胶囊与可见柱面的净距由 `verify_atrium_portal_pillar.py` 逐帧核对。绕柱路线沿 X＝8.25 米的外侧地面通过门架。

| 路线 | RTX 胶囊最小净距 | Intel 胶囊最小净距 |
| --- | ---: | ---: |
| 右侧 | 20.0 毫米 | 20.0 毫米 |
| 前缘 | 19.9 毫米 | 19.9 毫米 |
| 外侧绕柱 | 115.3 毫米 | 待验 |

RTX 绕柱路线在 Z＝27.903 米接地停稳。五条通过的回放均为零帧镜头进入角色胶囊。中央井柱 `native-106330720` 的进场待确认现有可站立路径。

[双设备收据](../acceptance/nr/evidence/2026-12-02/atrium-portal-pillar/results.json) · [RTX 右侧](../acceptance/nr/evidence/2026-12-02/atrium-portal-pillar/rtx-right-frame-93.png) · [RTX 前缘](../acceptance/nr/evidence/2026-12-02/atrium-portal-pillar/rtx-front-frame-93.png) · [Intel 前缘](../acceptance/nr/evidence/2026-12-02/atrium-portal-pillar/intel-front-frame-93.png) · [RTX 外侧绕柱](../acceptance/nr/evidence/2026-12-02/atrium-portal-pillar/rtx-bypass-frame-93.png)

## 贴栏横移与绕镜

生成联合可玩工程时，使用 `--rail-contact` 配置栏基。
联合生成命令可同时使用 `--rear-floor`。

```powershell
python -B archive/run.py endfield_native/prepare_atrium_controls.py $source $output --rail-contact
```

栏基的连续阻挡面沿用现有碰撞网格的水平轮廓。
底边和顶边高度分别为 1.01 米和 1.90 米。
镜头探测球半径为 0.14 米。

[贴栏路线](../../archive/endfield_native/atrium-rail-orbit.json)包含 540 帧和 187 项输入。
路线覆盖斜向冲栏、沿栏移动、近障绕镜和后退。
验收核对角色接地、胶囊间距和镜头近裁剪面。

RTX 批次 3800 与 Intel 批次 3805 完成同输入回放。
两台设备均为零帧离地、零帧镜头进入角色胶囊。
绕镜每步为 2.991 至 3.016 度。
镜头中心的帧间最小净距为 0.14224 米。

联合原路线由批次 3801 完成 780 帧复验。
[贴栏收据](../acceptance/nr/evidence/2026-12-02/atrium-rail-contact/results.json)保存各批程序和输入摘要。
[RTX 第 332 帧](../acceptance/nr/evidence/2026-12-02/atrium-rail-contact/rtx-frame-332.png) · [Intel 第 332 帧](../acceptance/nr/evidence/2026-12-02/atrium-rail-contact/intel-frame-332.png)

## 联合路线性能短测

共用 Release 以 1920 × 1080 和固定 60 Hz 步长回放联合路线。
第 301 至 780 帧用于计时，CPU 工作 P95 为 6.63 毫秒。
GPU 帧 P95 为 35.65 毫秒，超过 16.6 毫秒预算。
主场景阶段占 GPU 帧平均耗时的 92.19%。

[定向回放与计时收据](../acceptance/nr/evidence/2026-12-02/atrium-controls-1080p.json)

## 渲染通道与相机间隙

批次 3786 在同程序、同关卡和同输入下记录渲染通道。
主颜色平均为 20.15 毫秒，占 GPU 帧均值的 67.80%。
不透明快照平均为 5.24 毫秒，占 GPU 帧均值的 17.62%。
通道采样期间观测到软件热降频，数据用于成本归因。

地面补丁的回放使用两份网格及新增盒体复算球扫间隙。
后向路线的最小间隙至少为 50 毫米。
原路线的最小间隙为 1.75 毫米，重开处断开轨迹。
两条路线在出生后均持续接地。

[通道计时与相机间隙收据](../acceptance/nr/evidence/2026-12-02/atrium-controls-gpu-passes-1080p.json)

## 贴栏转镜验收

贴栏路线以 60 Hz 定步执行 540 帧及 187 项输入。
360° 环绕的单步角度为 2.991° 至 3.016°。
球心轨迹与静态碰撞体的最小距离为 142.24 毫米。
扣除球半径后，最小扫掠余量为 2.24 毫米。

出生后各帧持续接地，镜头在角色胶囊外。
镜臂在第 420 帧恢复至 3.974 米。
通用角落夹具验证连续转镜和长镜臂恢复。
原联合路线通过 780 帧回归，最小扫掠余量为 10.60 毫米。

[贴栏转镜收据](../acceptance/nr/evidence/2026-12-02/atrium-steady-orbit.json)

## 计算材质配对测量

同一 Player 和关卡按参考、候选、参考顺序执行 1080p 联合路线。
每轮预热 300 帧，统计随后 480 帧。
GPU 帧 P95 依次为 36.63、31.98 和 36.91 毫秒。
候选的 CPU 工作 P95 为 6.91 毫秒。

候选使用 16 个着色变体，共记录 306,852 次管线选择。
三张候选关键帧与首轮参考的 RGB 完全一致。
两轮参考的第 420 帧相差 12 个像素，最大差为 6 色阶。
逐帧角色、镜头及动画状态一致。

三轮均观测到软件热降频。
候选保留为隔离验证，正式预算仍待验收。

[计算材质配对收据](../acceptance/nr/evidence/2026-12-02/atrium-computed-material-pair.json)

## 台阶足底接地

批次 3836 在同一 Release Player 中回放原高差路线。
两轮均完成 1,640 帧和 87 项输入，角色、镜头和动画相位逐帧一致。
出生后零帧离地，高差为 1.040 米，折返角为 171°。
镜头近裁剪面在固定帧和插值采样中均无接触。
第 821、822 和 1083 帧的帧间球心净距低于 0.14 米的球扫半径。

足底校验使用莱万汀实际蒙皮，逐帧检查左脚 4,792 个顶点和右脚 4,784 个顶点。
第 650 至 1201 帧共有 504 个支撑样本，两轮各有 37 个超出 −2 至 10 毫米的净距区间。
第 930 帧右脚下穿 21.8 毫米。
第 777 帧左脚踝单步转过 162.9°，鞋底离地 164.3 毫米，水平漂移 143.8 毫米。
参考轮和候选轮的摆动期最深下穿分别为 158.6 和 114.6 毫米，95 个摆动样本缺少有效地面投影。
两轮的支撑净距与漂移均未通过，候选配置保留用于回放验证。

[台阶足底收据](../acceptance/nr/evidence/2026-12-02/atrium-step-foot-contact.json)

## 支撑脚踝扭转

支撑脚踝先对齐接地时记录的第一轴，再绕该轴求有符号扭转。
动画姿态测试覆盖 180° 扭转及其两侧的姿态，核对两条支撑轴。

批次 3853 用同一中庭、莱万汀模型及支撑配置完成 1,640 帧和 87 项输入。
第 777 帧左脚踝单步旋转为 5.2°，鞋底净距为 0.53 毫米。
第 667 至 802 帧左脚保持支撑，最大水平漂移为 4.2 毫米。
角色与镜头轨迹、动作样本和支撑相位通过逐帧核对。
第 930 帧右脚的下穿深度为 21.8 毫米，台阶足底的完整验收待完成。

[支撑脚踝回放收据](../acceptance/nr/evidence/2026-12-02/atrium-planted-ankle-turn.json)

## 横移遮挡与镜臂回退

镜臂根据平稳的目标位移预测近端遮挡，提前收缩并限制镜头位移。
墙角处同时检查镜头到达路径的球扫和当前目标视线。
径向位置不可达时，沿上一帧的可达视线搜索回退位置。

批次 3875 通过第三人称和相机轨迹两项检查。
通用墙角用例覆盖每秒 1.2 米的横移、连续球扫、镜臂收缩和恢复。
真实中庭高差与贴栏路线纳入 L2 联合回放。

[墙角走行回归收据](../acceptance/nr/evidence/2026-12-03/third-person-corner-l1.json)

## 跟随镜头启动与换关

跟随镜头激活时，先将当前场景的刚体装入查询世界。
首个可见姿态由球扫确定，并作为渲染插值起点。
查询准备在场景边界执行，固定步按正常顺序推进。

原创立柱与无遮挡入口的首两帧均通过定向检查。
两条入口各执行初次进入和换关检查。
原窄踏面与坡缝回放中的启动视线待 Player 复验。

[首帧视线收据](../acceptance/nr/evidence/2026-12-03/third-person-startup-sight-l1.json)

## 台阶支撑净距

支撑腿先按接触锚点求解，再用已变形的鞋底采样踏面高度。
检测到下穿时，只使用剩余抬升额度修正高度，保持水平锚点和支撑相位。
平齐踏面上的鞋底保持原接触高度。

批次 3886 通过动画姿态检查，覆盖通用台阶、平面支撑和抬升上限。
真实中庭右脚第 930 帧属于 1,640 帧高差路线，待该路线复验。

[台阶支撑回归收据](../acceptance/nr/evidence/2026-12-03/third-person-support-foot-l1.json)

支撑采样按水平包围盒划分九个区域，各取一个最低蒙皮顶点。
每脚最多查询十四个采样点，重复点只查一次。
抬升使用剩余踝部修正额度，摆动阶段使用最低点与四个外缘点。

窄踏面和斜坡接缝的定向测试均通过。
正式中庭第 1050 和 1051 帧的归因待 Player 回放。

[分区支撑验收收据](../acceptance/nr/evidence/2026-12-03/third-person-regional-support-l1.json)

支撑脚在模型空间核对髋、膝、踝形成的可达范围。
超出范围的锁定锚点沿过伸释放时长淡出。
释放从当前锚点起步，并跨接触相位连续衰减。

定向测试覆盖可达锚点、正常上阶和坡缝过伸。
原创窄踏面与坡缝的净距仍按 −2 至 10 毫米验收。
两条路线各有第 1、2 帧启动视线失败，单独复验。

[腿链可达性收据](../acceptance/nr/evidence/2026-12-03/third-person-leg-reach-l1.json)

## 原创绕行回放

同源回放在两条路线使用提前 54 帧的绕行动作。
坡缝与窄踏面均在第 426 帧越过 0.60 米。
第 430 帧的 Z 坐标分别为 0.9620 米和 0.9623 米。

两条路线的启动视线和全程镜头净空通过。
镜臂均在第 231 帧恢复。
第 381 帧起的 336 个支撑样本符合净距门槛。
胶囊与立柱最小净空为 0.328 米。

收据保留原动作与窗口 162 的坡缝范围失败。
中庭第 1050 和 1051 帧仍待归因。

[原创绕行验收收据](../acceptance/nr/evidence/2026-12-03/third-person-original-return-player-l2.json)

## 高差联合回放

批次 3898 使用批次 3896 的 Release Player，执行原高差路线的 1,640 帧和 87 项输入。
按运行时的父级变换复算碰撞，镜头球扫最小净距为 140.08 毫米，近裁剪面无接触。
第 821、822 和 1083 帧的球心间距均至少为 0.25 米。

角色轨迹从第 194 帧出现毫米级差异，原验收低台阶和返回平台两个窗口的地面高度均为 1.0357 米。
第 858 帧短暂离地，走跑混合和支撑相位的逐帧一致性未通过。
第 930 帧右脚在当前地面测得 0.51 毫米净距，原低台阶支撑待复验。

回放复用 531 份已登记缓存，只生成 176,850 字节的缓存项。
临时缓存清理后，原有缓存的数量、大小和时间戳通过核对。

[高差联合回放收据](../acceptance/nr/evidence/2026-12-03/third-person-height-l2.json)

## 正式踏面定位

批次 3908 用原生物理探针加载结构网格及正式父级，保存重开后核对两个踏面。
批次 3909 使用同一探针检查可见网格实例。
西侧两处踏面均命中 `native-84972912-draw-0`，可见表面与结构碰撞高度的最大差为 0.006 毫米。

正式结构碰撞继承捕获坐标基，原高差输入前往东侧。
西侧是现行碰撞和可见踏面一致的下行通道，高差验收输入按该通道迁移。
原高差收据保留实际覆盖和未通过项目。

[原生踏面定位收据](../acceptance/nr/evidence/2026-12-03/third-person-native-step-anchors.json)

## 西侧高差路线验收

批次 3922 通过 87 项输入的次序和镜像可逆性检查，在批次 3896 的 Release Player 完成 1,640 帧。回放使用正式中庭碰撞、莱万汀模型和原足底配置，耗时 155.4 秒。

角色第 214 帧首次偏离原路线的镜像轨迹超过 1 厘米。第 822 至 991 帧停在西侧上游，第 930 帧离正式低踏面探针约 3.02 米。此处右脚鞋底最低点下穿 5.26 毫米。正式踏面的第 930 帧支撑待验，西向候选输入保留在回放收据中。

回放共记录 71 帧遮挡和 49 帧离地。镜头运动的最小环境球扫净距为 141.60 毫米，近裁剪面未接触环境。第 226 帧镜头收至视线目标附近，距角色胶囊轴线为 254.96 毫米，低于 300 毫米门槛。镜臂验收和高差路线验收均未通过。

回放复用 531 个热缓存文件。受管运行目录新增独占数据 15,859,576 字节，临时独占缓存 176,850 字节，结束后已回收。原有缓存的数量、大小和时间戳通过复核。

[西侧高差路线回放收据](../acceptance/nr/evidence/2026-12-03/third-person-west-height-l2.json)

## 镜头与跟随角色胶囊

人物跟随相机使用角色胶囊的半径、半高和中心偏移。镜臂遇挡时，镜头到达路径同时考虑随帧移动的胶囊、环境球扫和当前视线。可达退让路径保留最远的有效落点，镜臂休止时仍随角色位置计算净距。

批次 3938 通过第三人称与相机轨迹检查。原生墙体夹具覆盖静止角色和批次 3922 第 222 至 227 帧的相对位移，逐段抽查镜头与胶囊的间距。真实中庭回放待纳入下一次联合验收。

[镜头与跟随胶囊回归收据](../acceptance/nr/evidence/2026-12-03/third-person-follow-capsule-l1.json)

## 西侧路线原生诊断

原生轨迹诊断从受管工程副本读取项目和 `--game-actions` 输入资产。`AzureThirdPersonTests --observe-project-replay <工程> <输入> <角色节点> <帧数> <报告>` 使用项目的玩法系统、脚本和物理碰撞。报告记录角色位置、接地、镜头位置及实际选用的视图。

批次 3954 取得批次 3922 的前 300 帧校准轨迹，角色位置和接地逐帧一致。工程打开时生成 532 份缓存，触发源目录写隔离检查。新增文件逐项通过封存摘要核对，回收独占数据 2,797,144,543 字节。

批次 3955 在独立副本中复用 795 份热缓存，执行物理发布工程的 1,640 帧和 87 项绕行输入。第 977 帧进入低踏面探针邻域，第 930 帧距探针水平 0.917 米。全程记录 13 帧离地，工程选用固定相机，正式踏面的第 930 帧足底和自由镜臂仍待联合验收。源工程文件通过写隔离复核。

[西侧路线原生诊断收据](../acceptance/nr/evidence/2026-12-03/third-person-west-route-native-l1.json)

## 正式联合工程

工程入口为 `assets_private/atrium-joint-production/playable.azureproject`。
关卡来自物理线的中庭发布工程，保留 53 个刚体和 50 项后廊新增绑定。
角色通过现有 14 个材质槽使用五份持久材质及脸部遮罩纹理。

运动图采用二版格式，由 `azure.animator` 引用。
装配将一版足底配置写入 `footPlant`，保留原生片段 9、7、8 的速度采样。
角色控制使用关卡中的 `azure.character`，自由镜头使用 0.14 米环境球扫。

在 AzureRender 根目录执行以下命令复建工程。目标路径指向新的输出目录。

```powershell
python -B archive/run.py endfield_native/prepare_atrium_controls.py `
  assets_private/physics-authored-structure/atrium/playable.azureproject `
  assets_private/atrium-joint-production-rebuild `
  --asset-source examples/endfield-atrium/production-animations `
  --asset-source assets_private/laevat_skinned/production-assets `
  --material-source examples/endfield-atrium/production-materials `
  --foot-plant-profile examples/endfield-atrium/playable-controls/foot-plant.json `
  --camera-collision-radius 0.14 `
  --link-immutable-inputs
```

批次 3971 在装配工程中选中自由镜头，经过 11 次定步后角色接地。
装配检查和两项动画夹具通过，原生鞋底探针读到左脚 3,594 点、右脚 3,588 点。
完整 Player 工程扫描、实景高差和联合帧时纳入后续验收。

[联合工程装配与启动收据](../acceptance/nr/evidence/2026-12-03/atrium-joint-production-assembly.json)

## 西侧踏面事件

批次 3986 使用正式联合工程的 53 个刚体，执行批次 3955 封存的 87 项输入，全程 1,640 帧。
接触观测复用正式动画解算和物理查询。
第 930 帧的踏面高约 0.451 米，距低踏面探针约 0.917 米。

角色从第 924 帧的 0.601 米踏面下行，第 985 至 1031 帧通过低踏面。
第 1014 至 1024 帧停步，角色水平位移为 1.11 毫米。
停步期间双脚保持支撑，右脚姿态标记最大水平位移为 1.21 毫米。
第 1061 帧回到约 0.601 米踏面，下降至回升期间持续接地。

镜臂共报告 137 帧遮挡，第 1081 帧收至 0.822 米，第 1111 帧恢复至 3.9 米。
环境球扫通过，镜头距角色胶囊轴线最近为 0.802 米。
全路线仍有 13 帧离地，末帧距出生点约 8.93 米。
原第 930 帧鞋底净距和实际渲染效果仍待验。

[冻结路线接触事件收据](../acceptance/nr/evidence/2026-12-03/atrium-frozen-tread-events-l1.json)

## 80 刚体实景回放

验收工程入口为 `assets_private/atrium-joint-verification-80/playable.azureproject`。
关卡通过标准碰撞组件接入 80 个刚体，其中 27 个来自后廊表面恢复。
批次 4001 使用同一份冻结输入完成 1,640 帧，保留停步与镜臂恢复的关键帧。

镜臂有 137 帧遮挡，第 1081 帧收至 0.822 米，第 1111 帧恢复至 3.9 米。
环境球扫、目标视线和角色胶囊检查通过，退出后的缓冲与图像分配均为零。

低踏面停步的 22 个脚底样本均在原净距门槛内。
全部 123 个支撑样本中有 20 个越界。
第 1050 和 1051 帧右脚下穿约 12.07 毫米，两帧都覆盖 3,588 个鞋面采样点。
第 1054 帧测得 32.55 毫米下穿，有 615 个点取得踏面查询结果。

第 930 帧仍位于约 0.451 米的踏面，原低踏面右脚验收待完成。
冻结路线还有 13 帧离地，末帧离出生点约 8.93 米，原冲刺窗口的角色速度为零。
本批画幅为 960×540，记录供操控与脚底验收使用。

[80 刚体实景回放收据](../acceptance/nr/evidence/2026-12-03/atrium-80-body-player-events-l2.json)

## 中庭 780 帧联合回放

批次 3896 使用 1080p、60 Hz 定步长和 19 项输入。第 301 至 780 帧的 GPU 整帧 P95 为 26.48 ms，CPU 工作时间 P95 为 7.56 ms。主颜色与不透明快照的平均耗时分别为 13.60 ms 和 4.12 ms。RTX 4060 Laptop GPU 在 80 W 功率上限下出现热降频，GPU 整帧耗时超过 16.6 ms 目标。

角色的 14 个材质槽通过回放前后资产核对。步行、跑步、抵栏、后退和第 451 帧重载通过检查。首帧初始化后，角色连续 779 帧接地。卸载后的缓冲区和图像计数均为零。

镜臂收缩与恢复检查未通过。批次 3801 在第 233 至 377 帧出现遮挡，批次 3896 全程未触发遮挡，最短镜臂为 3.975 m。按当前工程的四个静态网格、地板盒体和父节点变换核验，778 段镜头运动与 780 条视线到碰撞面的距离均至少为 0.25 m。第 166 帧是两次回放中角色位置首次相差超过 1 mm 的帧。

交叉复算覆盖第 233 至 377 帧。旧镜头路径在旧碰撞布局中有 126 帧低于 0.14 米球扫半径，当前世界碰撞布局内均至少为 0.25 米。当前镜头路径在两套布局中均至少为 0.25 米。高差路线的第 821、822、930 和 1083 帧见本页高差联合回放。

[联合回放收据、工程身份与关键帧摘要](../acceptance/nr/evidence/2026-12-03/atrium-joint-production-l2.json)
