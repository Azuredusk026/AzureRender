# 车站演出示例

> 文档类型：示例指南
> 状态：生效
> 更新日期：2026-12-28
> 适用范围：Last Platform 的编辑、播放与回归验证

[Last Platform](project.azureproject) 是一个最小的 Story v2 项目。
项目挂载包含文档、图片、查找表、继电器音效和短配乐。
运行逻辑来自公共挂载的[导演](../../assets_public/visual-novel/director.lua)和[角色库](../../assets_public/visual-novel/story.lua)。
项目使用[分层场景](assets/platform.azure2d)绘制车站，用[对话界面](assets/dialog.rml)接收输入。

## 编辑与播放

在编辑器打开 `project.azureproject`。
从“窗口”菜单选择 `Render Pipeline Workbench`。
在 `Draft Presets` 的 `Sequence Preview` 选择 `pan`。
拖动时间滑块，观察说话、闭眼和灯光横移。

切换到 `signal`，在 `2D Layers` 对照法线、遮罩与深度。
选择 `Level pose` 恢复关卡姿态与三维操作。

在 `Sequence Preview` 选择 `signal` 并定位到 0.30 秒。
在 `Preview in Viewport` 选择交叉溶解、灰度擦除、黑场、白闪或色差渐变。
在 `From` 选择离场节点，预览使用该节点末帧。
选择 `Bypass screen transition` 可检查同一时刻的入场姿态。

点击 `Play`，或将本项目路径传给 `AzurePlayer.exe --project`。
空格补全或推进对话，A 切换自动播放。
按 1 发送信号，再按 1 返回，按 2 等候。
S 和 L 分别用于保存与读档。
在站台画面点击灯柱上的 `Inspect lamp`，第一条线索进入 `quiet`。
台词显示完后点击 `Next`，选择同一位置的 `Light signal` 点亮信号。
热区随镜头移动。按 E 可触发首个可用调查点。详见[随包操作说明](GAME-GUIDE.md)。

编辑器播放使用会话存档。
Player 可通过 `--save-root` 指定独立存档根目录。
剧本在过渡中保存前一节点、时间、逐字状态和分支变量。
读档会重算进入当前节点的过渡。

## 取样位置

[剧本](assets/story.azluadata)按章节排列 `pan`、`signal` 和 `quiet`。
`pan` 使用平滑曲线移动相机，点光按线性轨道横移。
天空、城市、角色和信号灯的视差系数依次为 0.125、0.25、0.5 和 1。

| 节点与时刻 | 画面 |
| --- | --- |
| `pan` 0.25 秒 | 相机横移 12.5 像素，点光横坐标为 260，角色说话。 |
| `pan` 0.50 秒 | 相机横移 40 像素，点光横坐标为 340，角色睁眼。 |
| `pan` 0.70 秒 | 角色闭眼，等待选择。 |
| `pan` 1 秒 | 相机横移 80 像素，信号灯比人物多移动 40 像素。 |
| 从 `pan` 末尾进入 `signal` 0.30 秒 | 相机横坐标为 32，角色组右移 26 像素。 |
| `signal` 0.43 秒 | 音轨启动信号继电器。 |
| `signal` 0.68 秒 | 短配乐《末班车》开始。 |
| `signal` 0.80 秒 | 表情为 `talk`，姿态偏移为 `(38, -4)`，缩放为 1.03。 |
| `signal` 1 秒 | 角色微笑，界面转为琥珀色，镜头显示雨滴与波纹。 |
| `quiet` 0.40 秒后 | 角色退场，镜头天气关闭。 |

## 测试资产

全部图片为本例的原创像素图与程序测试纹理。
角色底图和四种面部状态共享 128 × 144 像素的坐标。
`normal.png` 用归一化方向模拟曲面。
`mask.png` 分区控制直射光、轮廓光与徽章自发光。

`curtain.png` 是 160 × 90 的单通道线性遮罩。
在纹素中心的归一化坐标上计算 `0.07 + 0.86u + 0.065 cos(8πv + 4u)`。
乘 255 并取整，得到从左侧展开的波浪边缘。
该图由示例程序化生成，与其余测试图共用项目许可。

`sunset.azlut` 包含 2 × 2 × 2 个线性浮点采样。
红通道为 `0.034 + 0.895R + 0.06G`，绿通道为 `0.009 + 0.81G`。
蓝通道为 `0.034 + 0.64B + 0.05R`，透明度为 1。
[项目配置](config/engine-settings.json)为共享泛光预留四级缩小纹理。
各节点控制泛光强度、调色权重和镜头参数。

[relay.wav](assets/relay.wav) 是原创机械开关声。以固定种子 2812 生成噪声，低通后叠加三次衰减脉冲。
单声道，48 kHz，16 位 PCM，时长 0.24 秒。

[last-train.wav](assets/last-train.wav) 是用 Sound 为本例生成的原创器乐短句。
从 7.5 秒录音保留前 4.8 秒，收尾淡出 0.48 秒，增益提高 12 dB，转为 48 kHz、16 位单声道 PCM。
画廊中的 `last-train-bgm` 和音源 `last-train` 引用这份录音。

## 视口调查点

在 `Story Writing` 选择 `Explore`，切到 `pan`。点击灯柱上、下方的标签可分别编辑两次调查的条件。
按 `Draw new` 后在视口拖出矩形，或用 `Draw copy` 沿用灯柱的条件和剧情目标。
拖动内部可平移，四个角可缩放，按 Esc 取消。拖动时间标尺检查热区是否跟随镜头。
用 `Follow` 绑定 `beacon`，在 `Conditions` 设置线索条件，在 `On click` 设置数值变化，按 `Apply` 保存。
[热区协议](../../docs/runtime/visual-novel.md#视口热区)说明画布坐标和数值分支。

当前剧本使用修订号 2 和 `last-platform-v2` 存档槽。原槽位保留在存档目录中。

## 多轨时间轴

在 `Story Writing` 切到 `Story Timeline`，选择 `signal`。
拖动标尺可同时查看五条轨道。拖动镜头轨的第二个菱形，观察视口与播放头同步变化。
用加号在当前时刻插入关键帧，双击菱形编辑参数，拖动转场色条右端改变时长。
启用 `Listen` 并从零秒按 `Preview` 试听继电器和配乐。`Audio` 可切换当前编辑的声源。单独拖动时间标尺时保持静音。
选中继电器可查看 0.24 秒脉冲的峰值包络。本节点时长为 1 秒，配乐轨显示落在该范围内的开头部分。
详见[关键帧与采样](../../docs/runtime/visual-novel.md#story-timeline)。

## 外部修改与当前节点试玩

在 `Story Timeline` 中选择 `signal`，把游标停在 0.78 秒。
开启 `Auto reload`，在外部编辑器中修改 [分层场景](assets/platform.azure2d) 的 `ambient`，保存后观察光照。
关闭自动检查后，可用 `Refresh story` 主动更新。
切到 `Writing` 并按 `Play current node`，导演会停在相同的节点时间。
按 `Stop` 返回写作。试玩只使用内存中的数据表副本。
[重载说明](../../docs/runtime/visual-novel.md#外部修改与试玩)列出了外部修改和撤销记录的处理规则。

## 变量与调查条件

从头运行站台，打开 `窗口 → 运行诊断`，选择暂停和固定参考值。
继续运行并点击站台灯，观察 `variables.clues` 从 0 增加到 1。
选择 `Next` 完成对白并返回，再次点击站台灯。`story.node` 变为 `signal`，`variables.lit` 变为真。
使用单步或只看变化逐项比较。[观察说明](../../docs/runtime/visual-novel.md#试玩时观察变量)列出脚本公开的字段。

## 分层动作对照

在工作台 `Draft Presets → Sequence Preview` 中选 `signal`，拖到 1 秒。
关闭 `Preview in Viewport` 下的 `Mesh` 和 `Particles`，再分别开启。
观察发梢、呼吸、城市倒影与立绘边缘。倒影复用 `town.png`，沿纵向翻转。
背景站台深度为 0.36，雨丝、光尘和落叶分别为 0.40、0.43 和 0.48，立绘为 0.55。
需要隔离屏幕雨滴时，在工作台将 `Lens Rain` 与 `Lens Ripple` 调到 0。
字段与排序见[网格柔动与粒子分层](../../docs/architecture/layered-2d.md#网格柔动与粒子分层)。

## 导出独立游戏

1. 打开本项目，在主工具栏选择「发布项目」。
2. 选择 Release x64 安装目录，在项目外指定空目录。
3. 勾选「便携 ZIP」和「启动自检」，点击「发布 Windows 游戏」。
4. 发布完成后定位自检截图，再点「试玩发行包」进入车站。
5. 调查灯柱，检查线索和点亮后的分支。点「结束试玩」返回编辑器。
6. 点击「复核文件」检查目录和 ZIP，再复制 ZIP 到交付位置。

解压后双击 `Last Platform.exe`。请保留同级目录和文件。
试玩与正式运行的存档隔离。目录规则见[游戏发布](../../docs/runtime/game-publishing.md)。

## 回归入口

[Lua 契约](tests/check_director.py)覆盖两版数据与跨关卡交接。
[工作台测试](../../tests/StoryDocumentTests.cpp)校验章节顺序、采样与错误恢复。
[双端回放](tests/test_replay.py)在独立副本中启动实际宿主。
编辑器和 Player 双端回放对应 `AzureEditor.VisualNovelGpu` 与 `AzurePlayer.VisualNovelGpu`。
`AzurePlayer.VisualNovelExplorationGpu` 另用屏幕坐标检查独立 Player 的调查分支。
Player 测试检查链接库与 CMake 目标的传递依赖，排除编辑器和 ImGui。

回放参数 `--executable` 指向本机构建的宿主。
编辑器回放追加 `--editor`。
使用 `--output` 指定新的受管子目录，可保留 `captures`、采样报告与 `link.json`。
字段约定见[视觉小说演出](../../docs/runtime/visual-novel.md)。

[热区编辑回放](tests/check_hotspots.py)通过视口反向框选、移动、缩放、撤销、重做和重开项目。
[独立 Player 回放](tests/check_exploration.py)仅提交鼠标坐标和按键状态，核对两条分支、线索存档与灯泡亮度。
[Windows 原生点击回放](tests/check_windows_pointer.py)单独运行，使用 `--package <目录>` 或 `--executable <AzurePlayer.exe>`，并指定 `--output <受管运行下的新目录>`。
使用 `--executable` 时可追加 `--project <热区编辑回放的输出目录>/场景调查/project.azureproject --created area-1`。
这一轮先点击新画的矩形，返回后点击灯柱。两处的客户区坐标由保存后的剧本和示例镜头位置计算。
在可用的 Windows 桌面上经调度器执行。采集期间保持鼠标静止，脚本将隐藏窗口对准当前指针，只向本次创建的 Player 窗口发送按下与松开消息。
脚本保存 292 帧、消息记录和两个独立验收存档。
[时间轴鼠标回放](tests/check_timeline.py)检查五条轨道的添加和拖动、转场时长、撤销重做、试听和重开。
[工作台鼠标回放](tests/check_workbench.py)使用真实的菜单、节点框和滑块。
通过 `dispatch.py` 运行，传入 `--executable` 和 `--output`。
前者指定编辑器，后者指定当前受管任务中尚未创建的子目录。
脚本隔离项目副本，检查按住滑块时的采样、撤销与重做。
读回图和 `proof.json` 记录像素变化、工作台开关和关卡姿态恢复结果。
