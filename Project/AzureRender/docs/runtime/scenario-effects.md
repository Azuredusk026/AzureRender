# 剧情镜头和屏幕效果

常驻界面项目通过 `uiPresentation.story.screenEffects` 配置剧情效果。发布时使用源材质的纹理引用与数值，生成原生屏幕组件。剧情播放器沿用章节游标和对白声部。省略配置时保留现有章节服务。

```json
{
  "materials": {
    "chromatic": "Assets/Material/Chroma.mat",
    "blackout": "Assets/Material/Dark.mat",
    "noise": "Assets/Material/Noise.mat",
    "move": "Assets/Material/Shift.mat",
    "glitch": "Assets/Material/Signal.mat"
  },
  "voice": {"highPassHz": 380, "lowPassHz": 2100, "pitch": 0.95},
  "camera": {"node": "camera", "binding": "Rig/Main", "clip": "Assets/AnimationClip/Intro.anim"},
  "glitchCamera": {"fieldOfView": 35, "nearPlane": 0.05, "farPlane": 1500},
  "sharing": "share-panel"
}
```

`materials` 和 `voice` 必填。对白通过 `mixerGraph.channels.voice` 路由。`camera` 可选，需要原始欧拉旋转轨迹和场景中的摄像机节点。`sharing` 是可选的 Canvas 控件源标识，显示与隐藏由剧情命令控制。

## 输入资源

| 效果 | 静态纹理尺寸 | 运行时输入 |
| --- | --- | --- |
| 色差 | 256 × 256、64 × 1 | 当前屏幕 |
| 单色噪点 | 64 × 1 | 扰动强度 |
| 黑场 | 32 × 32、64 × 1 | 遮罩方向和强度 |
| 画面偏移 | 1 × 32、64 × 1、32 × 18、32 × 1 | 当前屏幕 |
| 故障 | 64 × 1 | 原生第二视图 |
| 叠加信号 | 两张 32 × 32、32 × 18、64 × 1 | 覆盖率、时间线调制、网格和两组颜色 |

前五种效果按纹理尺寸匹配槽位，同尺寸槽位指向同一份 PNG。重复引用按内容摘要合并。这些效果的强度与扰动初值为零，第二相机初始关闭。

## 叠加信号

`azure.screen-signal` 使用两张独立的 32 × 32 色带 `ramp` 和 `ramp2`，一张 32 × 18 位移图 `flow` 和一张 64 × 1 时间线 `timeline`。前三张按最近点读取，位移图以边缘值延展，时间线使用线性插值。四张图均按 sRGB 解码。启用前须绑定全部纹理。

`ratio` 和 `unstable` 取 0 至 1，分别控制网格覆盖率与时间线衰减幅度。`dotScale` 取 1 至 128，表示纵向格数。`length` 取 −1 至 1，绝对值决定横纵格数比，负值水平翻转。`speed` 取 0 至 128 Hz，控制图案更新频率。

`color` 与 `color2` 为 RGB 三分量，各分量取 0 至 8。合成在场景和单色噪点之后、界面之前进行，源颜色按覆盖率混合后加到目标颜色，保留目标 Alpha。此通道独立于副相机与屏幕拷贝。`ratio` 为零时跳过，多个实例取覆盖率最高的一项，同值按组件遍历顺序选首项。

## 时序

`SetDirectionDelaySeconds` 只延迟下一条受控屏幕指令。指令按触发时刻、原始行序执行，剧情游标继续读取。新指令接管同一效果时，旧计时器失效。黑场、故障和偏移的持续时间为 −1 时保持至后续命令或章节结束。

`DirectionChromaticAberration`、`DirectionMonochromeNoise`、`DirectionAdjustAllUnstable` 和 `VoiceDefectRatio` 接收强度、过渡秒数和缓动枚举。数字 0 采用二次缓出，未知标签按线性处理。对白滤波在原混音与指定通带之间变化，保留音量、静音和测量开关。高低通与音高组合用于近似通话失真。

`DirectionGameStartCamera` 采样源欧拉曲线。导入器处理常值段、非加权三次切线、轴向转换和角度跨界。镜头播放完成或取消后恢复原始姿态。`CameraStop_1` 控制原生画面保持。

共享面板命令只控制已绑定的界面。字幕命令交由现有舞台服务顺序处理。读档时恢复持续效果，跳过已结束的限时脉冲。章节退出清除排队计时、滤波和镜头状态。

## 场景模糊

运行时组件 `azure.screen-blur` 的版本为 1。`radius` 表示渲染分辨率下的采样半径，范围为 0 至 12 像素。`weight` 范围为 0 至 1。两个字段都默认为 0，可以通过脚本逐帧设置。

多个节点同时生效时，取 `radius × weight` 的最大值。正值暂时替代镜头景深半径，使用全画面等半径采样，保留天气层和顺序设置。模糊作用于场景颜色，随后计算辉光、调色与界面合成。所有节点归零后，本帧直接使用原镜头设置。

导入器从 `directions.projection.opening.volume` 读取强度和非加权关键帧。强度以像素为单位映射，上限为 12。关键帧保存左右切线与阶跃标记，按三次 Hermite 曲线或保持段采样。运动和模糊各自使用片段持续时间，中断或读档时清空瞬时权重。

## 按节点控制材质发光

版本 1 组件 `azure.material-emission` 以 `slot` 选择源模型材质槽。优先使用明确的 `azureSlotId`，其余槽按资产系统的唯一名称或序号解析。空槽表示停用。空 `targetNode` 使用组件所在的渲染节点，填写目标节点后可由多个控制节点分别驱动同一渲染器的不同材质槽。

`gain` 是 0 至 32 的有限倍率，默认值为 1。0 熄灭自发光，1 按源颜色、发光贴图和 `KHR_materials_emissive_strength` 显示。脚本可以逐帧写入倍率。基底透明度、模板操作、其他实例和材质资源保持独立。

渲染器在帧快照中按物理实例和局部材质槽记录倍率。隐藏对象重新可见后按当帧状态解析。颜色绘制按透明度和倍率连续分段，纯深度绘制只按透明度分段。已实例化对象的未知槽、同一实例同槽的多个写入者和越界倍率均触发错误。
