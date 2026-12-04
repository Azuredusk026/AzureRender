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
| 身体基础层 | 366 | 按原标识挂载 49 个状态，逐项登记转场与片段依赖 |
| 注视层 | 1 | 独立眼骨绑定、限角和头眼协同 |
| 表情层 | 20 | 20 个状态经私有角色面部形变回放与逐态采样 |
| 说话层 | 2 | 说话、中性及表情叠加经私有角色回放 |
| 附加动作层 | 1 | 叠加参考、掩码和独立相位 |

参考控制器共 390 个序列化状态、504 条状态转场。统计以控制器序列化记录为准。正式工程按可达输入、有效姿态和道具反馈逐项验收。运行时版本五支持固定片段层，多层状态与转场需要独立验证。私有角色验收追踪骨架层级、蒙皮权重、动画采样与视线输出。运行时双眼凝视夹具提供通用接口证据。

## 私有角色眼部绑定

Recovery 的角色骨架有两条眼部链。脸部原始网格的 3,914 个顶点绑定颈和头。五个骨骼表含眼骨的原始渲染器均未向眼骨分配顶点权重。三条视线形变作用于同一组 324 个脸部顶点。

转换器沿渲染器骨骼表补齐父节点。私有脸部保留两条蒙皮绑定和 57 个形变，头发保留两条眼部链。独立眼骨交付需要私有角色的有效眼部顶点绑定、角色动画层采样和 Player 视线回放。

## 私有角色教程回放

正式教程在独立 Player 中完成。七部件的 436 次状态采样保持同步。记录 11 个片段索引和 8 个已发布状态。七部件的身体附加层持续更新，六部件的视线叠加在教程结束后清除。

待机时左膝内角约 65.2 度，右膝约 62.0 度。大腿与水平面的夹角约为 0.5 至 1.4 度。角色和椅子同帧绘制 4,247 帧。座面接触和脚部支撑仍需独立测量。

四个眼骨在 6,750 帧中均可取样，局部转角变化小于 0.000002 度。左视形变权重最高为 1.206。上视和下视在本次路线中均为零。独立眼部变形需要私有角色有效蒙皮，上下视需要可达输入和独立回放。

按源片段摘要核对，身体基础层有 47 个状态引用可匹配到已装配片段。教程投影绑定 14 个可唯一定位的参考状态，实测发布其中 2 个。图中有 11 组同名状态。逐项装配以序列化标识和机器路径为准。

[私有角色回放收据](evidence/2026-12-04/room-private-actor-player-l2.json)登记片段、形变、坐姿、资源释放和全量状态清单摘要。

## 身体基础状态

身体状态使用源文件编号和机器路径定位。49 个已匹配状态共用七部件的原生片段索引与时钟。11 条直接定时转场保留原混合时长、归一化退出时刻和目标偏移。全量清单保存原转场条件与行为编号。尚待转换片段的状态有 315 个，源控制器另有 2 个状态未引用动作片段。

正式 Player 的 1,190 帧回放覆盖两条定时链和两个名称相同的相机循环状态。七部件各有 760 个同步样本，实际发布了 7 个源状态编号。相机循环的两个编号分别进入同一片段，并各自从起始时刻播放。三条定时转场在第 205、276 和 469 帧生效。带偏移转场按源时刻 3.2477 秒起播，首个绘制样本为 3.2494 秒。

待机阶段的 90 个同帧样本同时记录角色和椅子。左右膝内角分别约为 65.17 度和 61.96 度，左右大腿与水平面的夹角最大分别约为 0.79 度和 1.43 度。Player 退出后的缓冲和图像计数均为零。[身体状态装配与回放收据](evidence/2026-12-04/room-private-body-graph-l2.json)

## 身体片段转换

独立 Unity 工程以原 Avatar 和 371 个骨架节点采样。握拳循环片段按 30 Hz 取得 32 帧，书桌入场片段按 60 Hz 取得 107 帧。七部件共享片段索引 36 和 37。39,754 次局部变换对照的最大旋转误差为 0.000005273 度，最大位移误差约为 0.000000104 米。脸部模型随片段分别保留 55 条和 51 条源形变曲线。

正式 Player 绘制 1,340 帧，七部件各有 960 个同步样本。两条新增出边在第 217 和 820 帧生效。循环相隔 62 个绘制帧，六个关节的世界坐标在记录精度内一致。角色回待机后与椅子同帧绘制 80 帧，左右膝内角约为 65.17 度和 61.96 度。缓冲和图像计数在退出时归零。

书桌片段的衣料和朝向事件随输入登记，待接入对应的音效与视线处理。全量清单记录 11 个在实景回放中已发布的身体源状态标识。[首批片段转换收据](evidence/2026-12-04/room-first-body-clip-conversion-l2.json)

## 私有表情与说话层

表情目录按源状态文件标识、动画资源 GUID 和整数参数绑定。20 个表情态共有 854 条脸部形变曲线。两个中性片段分别保留 3 条和 7 条曲线。说话态保留 9 条曲线，以启停信号与表情状态叠加。

独立工程通过五个正式场景启动。七部件使用已登记的 36 片段模型，基础 Room 图的 34 个片段保留原索引。正式 Player 绘制 1,430 帧，其中 1,239 帧可读取私有脸部形变。20 个表情和 2 个说话态各取三个绘制样本，最大权重误差为 2.87 × 10⁻⁸。20 组表情采样彼此可区分，口型采样最大权重为 0.7982。收尾后连续 27 个抽查帧保持表情覆写清除。

回放从只读发布清单核对程序和 999 个着色器，运行缓存、存档和角色模型副本位于独立受管目录。退出后缓冲和图像计数均为零。全量清单按状态标识保存 22 个表达状态的引用、可达性、原始曲线和绘制抽样。

[表情与说话层收据](evidence/2026-12-04/room-complete-face-layers-l2.json)

## 参考窗景矩阵

| 参考编号 | 装配状态 |
| --- | --- |
| 11–14 | 本机四档天空兼容工程挂载白天、日落、夜晚和多云。 |
| 20、22、25 | 城市、甜点和摩天轮分别有独立历史工程。待接入共享验收入口。 |
| 3、26 | 原创风铃和项目绿植验收模型装配，参考材质及控制器继续核对。 |
| 24 | 真实郁金香网格通过绘制和冷开，真实主贴图通过标准 PBR 兼容验收。 |
| 27 | 原网格的单材质槽装配真实底图，叠加光层、独立极光和移动端分支待验。 |
| 0–2、4–10、15–19、21、23、28 | 18 项待挂载。正式房间的雨幕、晨暮和海岸提供兼容回归。 |

300 帧 Player 回放覆盖四档天空、回到多云并再次切换白天。独立 Player 冷开在首个房间绘制帧恢复白天。两次退出的缓冲和图像计数均为零。

29 个编号和引用校验见[装配核验收据](evidence/2026-12-04/room-assembly-l2.json)。雨场、雷雨和雪需要独立输入与同档验收。正式项目的单档雨幕保留干湿状态及过渡相位。

## 窗景批量装配

窗景清单以编号关联模型、材质、贴图和控制器。29 项中有 21 项含粒子系统，5 项含动画控制器。导入器接收独立 GLB、实例变换及可选动画片段，经 Room 的 G 键目录选择。

24 号网格按原字节加载，70 帧冷开取样同时恢复雨幕。主贴图 `t_env_tulip.png` 通过材质 UUID 绑定。在同机位窗格测区，11,738 个像素差值超过 5 级。上方控制区为零。

`mt_env_tulip.mat` 的第二张贴图和 `FurinShader` 风动需要原生材质映射。原创风铃和静态绿植分别验证带动画和无动画的装配。[批量装配收据](evidence/2026-12-04/room-window-assembly-batch-l2.json)

## 窗景材质槽

窗景清单版本二在 `materialAssets` 中登记原生材质、贴图及相邻的 `.azmeta`。每条记录提供相对清单目录的 `path`、文件摘要 `sha256` 和元数据摘要 `metadataSHA256`。模型实例通过 `materialSlots` 将源槽标识映射到材质 UUID。导入由 `AzureMaterialValidator` 解释材质、核对图片依赖和 GLB 槽位，并向独立 Room 写入关卡绑定。版本一清单继续用于独立 GLB 及动画片段。

27 号装配使用 `m_env_dione` 的已有 GLB 和原始 `t_env_ferriswheel.png`。原生无光照画像使用 0.5 的透明裁切阈值。源场景在同一子网格上的加法光层使用 `mt_env_dionelight.mat`，独立极光使用 `Shader Graphs_Aurora.shader`，叠加光层和极光分别待装配并验收。24 号使用既有标准 PBR 画像。原创风铃的横梁和管体分别绑定独立材质，验证同一实例的两个源槽。

[材质槽回放收据](evidence/2026-12-04/room-window-material-slots-l2.json)记录两次窗景切换回放、冷启恢复、同机位像素和资源释放。

## 复验入口

Room 与 UI 使用同一个注册曲库作为只读输入。以正式项目为基础，使用 `build_music_room` 生成各自的新目录。素材源、资产元数据、运行缓存和存档按装配入口分配。元数据与存档写入受管目录，源端保留原始内容。

运行前在受管目录准备输出路径。参考目录可以通过只读索引工具重新生成。

```powershell
python -B -m tools.npr_room.animator_inventory --source $recoveryProject --output $workRoot/animation-graph.json
python -B -m tools.npr_room.opening_face_layers --source $recoveryProject --source-receipt $faceSource --graph $workRoot/animation-graph.json --models $faceModels --skeleton $faceSkeleton --all-facial-states --output $workRoot/face-catalog.json
python -B -m tools.npr_room.compile_room_body_states --graph $bodyGraph --controller $workRoot/animation-graph.json --assembly $roomStateInventory --clips $bodyClipInputs --output $workRoot/body-graph.json --receipt $workRoot/body-bindings.json
python -B -m tools.npr_room.window_scene_inventory --source $recoveryProject --output $workRoot/window-scenes.json
python -B -m tools.npr_room.build_music_room --room examples/npr-room --registered-room $registeredRoom --output $workRoot/shared-room
python -B -m tools.npr_room.assemble_room_window_catalog --room examples/npr-room --bindings $windowBindings --material-validator $materialValidator --output $workRoot/window-room
python -B -m tools.npr_room.test_room_sky_cycle_player --project $skyProject --bindings $skyBindings --player $player --resources $resources --cache-seed $cacheSeed --output $workRoot/sky-check --phase Cloudy --phase Day --phase Sunset --phase Night
```

`$registeredRoom` 指向只读统一曲库工程。天空使用 `room-time-sky/project.azureproject` 及同目录的 `window-time-receipt.json`。验证器将素材挂载到受管项目副本，再以独立 Player 进程核对首轮切换和存档冷开。
