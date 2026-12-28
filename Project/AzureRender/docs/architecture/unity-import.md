# Unity 场景导入

> 文档类型：架构说明
> 状态：生效
> 更新日期：2026-12-28
> 适用范围：Unity 文本场景、预制体与独立 Player 工程

[编译器](../../tools/importers/unity/compile.py)从 Unity 文本工程生成可移动项目。
输入可为含 `Assets/` 的工程，或仅含一个工程的上级目录。
场景与外部资产通过 `guid`、`fileID` 配对。
编译进程只读源工程，使用 Python、PyYAML、NumPy 和 Pillow。

## 使用

以下命令从引擎目录运行。两个场景均使用[原创夹具](../../tests/importers/unity/fixture/Assets)。
编辑器打开输出目录的 `project.azureproject`。
Player 通过同一项目的 `startupScene` 加载关卡。

```powershell
$dispatch = "D:/Projects/FYP-coordination/tools/dispatch.py"
$python = (Resolve-Path "build/reinstall-environment/venv/Scripts/python.exe").Path
foreach ($scene in "Gallery", "Mechanism") {
    $run = python -B tools/artifact_cleanup.py --new-run unity-import --planned-bytes 16777216
    $name = Split-Path $run -Leaf
    python -B $dispatch run --owner A1 --task "unity-$scene" --run $name --kind build --cpu-only --estimate 15 --timeout 145 --command $python -B -X utf8 tools/importers/unity/compile.py tests/importers/unity/fixture "Assets/$scene.unity" "$run/project" --strict
    if ($LASTEXITCODE -ne 0) { throw "Unity import failed" }
    Write-Output "$run/project/project.azureproject"
}
```

输出目录须位于源工程之外，且首次生成时为空缺。
编译器在输出目录旁暂存文件，成功后一次发布目录。
重复导入请选择新的输出目录。
二进制场景、丢失引用及重复标识会终止转换。
`--strict` 将未映射项也作为错误处理。
普通模式把可识别的缺项写入清单。
单个来源文件默认上限为 128 MiB，可通过 `--max-asset-mib` 指定。
需要指定着色器或材质画像时，用 `--material-profiles` 传入[显式映射清单](unity-material.md)。
编译结果以 `materialProfiles.sha256` 记录清单内容摘要，便于跨目录复核。

`--clip-workers` 可在同一次导入中使用 1 至 6 个 CPU 进程。
默认单进程。独立的 Humanoid 文本片段可并行采样。
主进程按控制器顺序合并依赖、诊断和通道，再分配共享节点。
资产登记和哈希复核使用受控的独立 I/O 并发，仍按输出路径归并，
不会改变产物排序和摘要。
验收后按[产物管理规则](../development/artifact-retention.md)封存任务。

### 运行时适配清单

`--runtime-config` 接受 `schemaVersion: 1` 的 JSON 清单。清单可声明
`materialProfiles`、装饰槽位的 `selection` 或名称规则、四套
`lightingScenarios`，以及后续运行时适配项。材质画像路径相对清单所在目录解析，
导入报告同时记录运行时清单和材质画像的 SHA-256。
启用材质画像时，编译器会将原始清单复制到
`assets:/material-profiles/<文件名>`，并在 `runtime-adapters.azluadata`
登记资产路径、SHA-256 和规则数量。独立 Player 因此可以在包内复核
GUID 画像，而不依赖导出机的绝对路径。

最大 Canvas 自动成为通用主 HUD 挂载。关卡节点写入 `azure.game-ui` 组件，
组件资产指向生成的 RML。RML 头部显式链接同名 RCSS。
Sprite 以 `m_RD.textureRect` 的左下原点坐标裁取图集区域。
导入器按 `textureRectOffset` 还原逻辑尺寸和透明留边。
未提供渲染矩形时使用 `m_Rect`。越界或缺失纹理保留透明容器与来源诊断。
PNG 保留直通 Alpha，渲染器上传前执行一次预乘。
图片路径相对 RML 所在的 `assets` 目录解析。
RectTransform 锚点导出为百分比定位，轴心偏移使用边距声明，生成的 RCSS
不依赖 RmlUi 未实现的 `calc()`、`object-fit` 或继承色值语法。

装饰槽位的默认选择在导出时写入 `decorationSlots` 和
`runtime-adapters.azluadata`，并在 `decorationBindings` 中保留静态合批和
SkinnedMeshRenderer 的可见性键。节点与网格绑定保留变换键，运行时可以只按槽位
修改可见性而不丢失候选变体。场景级 `lightingScenario` 记录主方向光、天空和
室内灯开关，四个入口共用资产挂载并保留各自环境参数。

使用 `augment_package.py` 复用既有导出时，工程级 `project-data.azluadata`
会复制到包内 `assets:/`，并在运行时清单登记 `sceneFlow`、`audio` 和
`masterData` 的表名、数量与连续转场。场景表仍按 Build Settings 排序，
音频条目继续通过 `music`、`ambient`、`voice` 和 `sfx` 角色解析。

真实工程需要保留自定义着色器属性时，可同时指定
`--preserve-unity-properties`。标准 PBR 字段继续进入引擎材质画像，其他
Unity 属性写入材质的 `unityImportProperties` 扩展，并在导入清单中计入
`preservedCount`。该开关不会改变默认夹具对未映射属性的严格诊断。

## 资产与场景

| 来源 | 项目输出 |
| --- | --- |
| GameObject、Transform | 关卡节点保留名称、父子关系与局部变换。不可见祖先影响所属网格、相机和光源。 |
| PrefabInstance | 递归展开源预制体，以实例路径区分重复引用。支持属性替换、数组元素与对象引用。 |
| 外部预制体引用 | [预制体编译器](../../tools/importers/unity/unity_prefabs.py)按来源复用 `.azureprefab`。每个引用保留对象类型、目标节点、所属对象和字段路径。 |
| 相机、灯光 | 相机保留投影、视角和裁剪距离。点光、聚光和方向光进入关卡灯光表。 |
| 文本 Mesh | 解码顶点流、索引和三角子网格。保留位置、法线、切线、颜色、UV0 与 UV1。静态合批按渲染器的子网格范围还原局部坐标。内置几何支持立方体与四边形。 |
| SkinnedMeshRenderer | glTF 保存骨架、逆绑定矩阵、四权重与单帧形变目标。 |
| Unity Material | 源材质槽绑定独立的 `.azurematerial`。原生配置引用图像 UUID，网格内嵌同一表面定义。 |
| RenderSettings | 场景保留环境色与强度，原始设置进入清单。 |
| 全局 Volume | 按优先级处理覆盖与权重，生成启动时的后期参数和分级查找表。 |
| 局部 Volume | 将启用的单个盒体或球体写为世界空间后期组件。保留过渡距离、权重与逐字段覆盖。 |
| Canvas、RectTransform、Image、TextMeshPro、Button | 生成确定性的 `.rml`、`.rcss` 与控件清单，关卡通过 `uiDocuments` 引用。锚点和边距转换为 CSS 百分比与像素组合。 |

坐标采用 Y 向上，转换时反射 Z 轴。
顶点、骨骼和动画使用同一基变换。
三角形换序，纹理纵坐标随图像约定翻转。
Transform 的欧拉分解匹配引擎局部矩阵顺序。

直接引用保留预制体定义，实例由关卡的 `prefabs` 数组创建。
组件引用指向组件所属的变换节点。
主资产编号 `100100000` 可指向唯一根对象。
循环依赖、未知对象或没有所属变换的引用会终止发布。

输出目录可整体移动。
控制器、模型、预制体和关卡在导出时即有 `.azmeta`。
标识来自场景身份和挂载内相对路径。
源材质与图像沿用各自的资产标识。

标准材质支持主色、主纹理、金属度、光滑度和法线。
遮罩图按引擎通道顺序重排。
材质也支持 HDR 自发光、双面、透明与裁剪。
显式 `_UseEmission` 为零时，颜色和贴图均不产生自发光。
单行渐变及水平立方体色带分别映射至原生配置。
审计清单列出材质属性总数、映射数和每项去向。
自定义属性、纹理变换及不兼容的色带尺寸产生诊断。

带有同名时间子节点且存在一个启用默认项的环境组会生成 `variantSets`。
每个烘焙入口复制节点可见性后再选择 `day`、`sunset`、`night` 或 `cloudy`，
不会让后一个入口覆盖前一个入口。环境壳层从两侧绘制，窗口和玻璃语义节点
保留几何并以透明表面导出，便于天空纹理透出。无法由通用规则判断的运行时
装饰选择仍保留原始 `m_IsActive` 和组件启用态，交由 `variantSets` 或上层
数据契约切换。

同一父节点下具有多个同族可渲染子节点且仅有一个初始激活项时，导出器会生成
`decorationSlots`。槽位记录 `headwear`、`headphone`、`eyewear` 或 `cup` 的默认根节点、
候选名称和初始激活态，运行时可以按槽位切换，不需要为具体工程编写对象脚本。
规则可选 `hideAncestorNameContains`，用于过滤同一装饰资产在特定祖先层级下的重复实例。
带 `meshNode` 的共享 glTF 绑定只写入 `AZURE_node_opacity`，不会把整个角色资源设为不可见。
扩展写入时同步登记 `extensionsUsed`，静态批次和共享角色均可安全加载。

### 画布布局与初始状态

`unity_ui.py` 为每个 Canvas 写入 RML、RCSS 和控件清单。
清单包含来源、控件类型、锚点、轴心及尺寸。
同一节点的图片与按钮共享定位，图片透明度独立于子控件。
九宫格按原始边距保留四角，平铺图按参考尺寸从左下铺排。
平铺末端裁切，图集裁边还原的透明像素参与布局。
输入框使用其引用的文本子节点呈现内容。

`unity_ui_layout.py` 按序列化的 `m_Children` 恢复绘制顺序。
画布按参考宽度或高度缩放。未配置缩放器时使用像素。
横纵布局组支持固定子项、间距、填充及对齐。
布局计算遵循轴心与父级缩放。非端点匹配权重按就近轴处理。

对象继承 `m_IsActive`。禁用组件保留所在节点的子树。
CanvasGroup 分别控制透明度、交互开关和射线命中。
嵌套组的透明度逐层相乘。RmlUi 显式透明度会覆盖继承值，
因此图片使用组透明度与自身颜色透明度的乘积。全不透明图片继承按钮的悬停效果。
`uiState` 记录 `initiallyVisible` 等字段及控件数量。
初始隐藏的菜单使用 `display:none`，由脚本响应输入后显示。

可选的 `uiPresentation` 按源对象标识配置画布。
`rootChildren` 选择主分支，`exclude` 过滤非运行内容。
`rects` 补充运行时布局，`initiallyHidden` 定义初始隐藏组。
`summaries` 保留折叠读数和指定按钮。编辑控件仅在展开后接收输入。

`menus` 关联入口按钮、面板和菜单项，`switches` 声明互斥状态。
`unity_ui_actions.py` 为所选画布发布脚本、库清单和数据表。
`runtime.input` 登记无键位的按钮动作，保留已有键位绑定。
脚本通过 `ui.click:<control-id>` 消费实际输入。
关闭按钮与 Escape 共用 `ui.close`。
缺少目标、重复菜单或已占用脚本槽时拒绝装配。

启用 `uiPresentation.locale` 时，导出器从主数据的记录数组提取
`ID`、`ZhHans` 和 `En`，支持 `zh-Hans` 与 `en`。
相同标识的译文须一致。单列为空时使用另一列。
无法匹配的 `ui_*` 文本留空并登记在画布的 `localization.missing`。
首帧直接写入转义后的译文，脚本表仅保存用到的双语标签。
语言项按控件标识更新文本。日期和时间读取会话日历。
文字控件使用随引擎分发的 `Noto Sans CJK SC` 中文字体与拉丁字体。

### 固定包复核

配置 `materialProfiles` 并启用 `refreshBoundMaterials` 后，
固定包更新从源材质重算已绑定的规则。移除规则后恢复原始属性。
材质与着色器匹配共用首次导出的编译逻辑。
逐项校验资产标识、纹理内容与顺序、UV 变换和透明度。
全部检查通过后才写入原生材质和映射记录，并保留环境几何的双面设置。
纹理布局、透明度或 UV 变换改变时须完整导出。

`unity-import.json` 的 `outputs` 记录发布文件的 SHA-256。
Player 管理的 `.azure/cache` 属于可变缓存，排除在导出清单之外。
复拍后应重新校验输出摘要，以及资源与 `.azmeta` 的一一对应关系。

主界面复核采用原版客户区、带界面的实拍和同帧场景底图。
通过[像素与文字检查工具](../../tests/importers/unity/hud_evidence.py)比对遮挡面积、
底栏混合、原始键名和字体覆盖。先核对光照、视角、动作和输入时序，
再检查目标区域是否被遮挡。通过点击回放后仍需对照原版检查实际画面。
检查步骤见[主界面与时段验收](../acceptance/unity-a1/phase5-hud-2026-12-28.md)。

[角色姿态检查](../../tests/importers/unity/player_evidence.py)从启动关卡解析实际挂载的模型。
带动画选项的模型还要计入选项图层的片段数。
选取关节和顶点时使用装配后的图元顺序，校验运行时片段、采样时刻和实际位移。

### 初始动作与手持物

`rigPresentation` 通过已绑定的渲染器找到角色骨架。
`state` 指定控制器已有的动作，`hide` 隐藏此时不用的角色附件。
`show` 启用同一骨架上已有的渲染表面。每项只允许在显隐清单中登记一次。
`parameters` 设置动作入口所需的整型、浮点型或布尔型参数默认值。
保留源控制器的退出条件，参数必须与入口动作一致，防止首帧后立即退出。
各时段的动画组件和派生动作图使用同一初始状态。

`props` 将独立的蒙皮道具绑定到角色已有的子骨架。
导入器沿父子关系匹配骨骼，追加逆绑定矩阵并重排道具关节索引。
道具曲线使用原始采样和插值，随初始动作一起播放。
独立渲染器隐藏，基础骨架、材质和动画索引保持稳定。
骨骼路径有歧义、关节缺失或曲线冲突时停止发布。

装饰菜单的 `prop` 项指定场景渲染器和默认可见性。
各时段发布前统一应用默认值。常驻切换时保留玩家选择。

### 图标状态与本机阅读

`imageSets` 引用原工程的图标表和状态字段。初始图标直接写入 RML。
触发 `look` 时只替换目标图标，固定图标保留初始值。
头像和状态角标可通过 `trigger` 与 `alternate` 打开同一面板。
`menu` 操作先关闭当前面板，再打开指定菜单。

`reading` 从分组表读取标题与解锁条件，从正文表选取指定的文本指令。
只列出配置等级内、无需前置事件或内容条件的章节。各分类保留原表顺序。
标题和正文使用同一张双语表。阅读位置在会话中保留。
菜单标题为关闭按钮留出宽度。章节标题与正文分行显示，长文本自动换行，正文可滚动。
阅读面板只显示文字，不执行源脚本，也不写入剧情进度。

### 侧栏与界面显隐

`uiPresentation.panels` 配置界面显隐按钮及对应分组，隐藏后保留恢复按钮。
菜单可以附带一页笔记、定长清单或月历。月历读取游戏日历，清单可按日期判定打卡状态。
笔记在点击保存后写入指定项目存档槽，清单在增删和勾选后写入。
存档按 Lua 连续数组传输，笔记保存为 `[1, 正文]`，清单保存为 `[1, [[正文, 勾选标记], ...]]`。
首项为格式版本。每日打卡使用本地日期作为勾选标记。
传入 `--save-root` 时使用指定目录下的项目存档，省略时使用会话存储。
写入失败时保留面板中的内容并显示提示。输入文本通过控件值和纯文本接口读写。
切换面板先关闭原面板，退出操作须经过确认窗口。

### 计时器和提示音

`uiPresentation.timers` 绑定计时器的待机区、运行区、数值和控制按钮。
初始值来自原始文本控件，预设和单步调整同步更新折叠摘要与编辑区。
共享按钮下完全透明且无独立回调的子图像由父按钮统一接收点击。
运行脚本按固定步推进创作、休息和正计时，支持暂停、继续、跳过当前阶段及复位。
切换模式时关闭当前编辑区并结束计时。提示音按主数据编号成对导出，
使用独立音源，允许试听、切换和静音。需要在运行时激活的停用对象须显式列入
`initiallyHidden`，其余停用对象保持不挂载。

### 常驻时段切换

`uiPresentation.residentLighting` 按顺序列出同一场景的光照预设，首项作为启动时段。
每个预设对应一个菜单按钮。导出器检查节点、资源、反射环境以及预设和按钮的一一对应关系。
`project.azureproject` 启动 `assets:/lighting-hud.azurelevel`，主界面写入
`azure.lighting-selector.index`。切换时保留相机、角色、脚本和音源实例。
`uiPresentation.residentLightReceivers` 可按灯光标识限定常驻关卡的受光对象。
`surfaces` 只照场景表面，`characters` 只照角色。未列出的灯光保留原受光分组。
每个标识必须唯一对应一盏灯。分组随常驻关卡写入，四时段共用，独立烘焙入口保留源设置。
`compactCanvas` 允许常驻关卡省略已进入 RML 的纯布局子树。挂载点及被场景引用的节点和祖先保留。
`compactStatic` 可省略所有时段均不可见、无引用且只有渲染组件的静态叶节点。
任一外部脚本存在时保留全部静态节点。时段列表、装饰菜单和场景组件引用的节点始终保留。
原首项的独立场景通过 `lighting-primary.azureproject` 打开，其余独立场景沿用各自入口。
在独立场景里选择时段会加载目标独立场景。刷新包时从独立烘焙结果重建常驻场景。

### 播放列表

`uiPresentation.music` 指定曲库、控制器图片字段、音乐栏和翻页控件。
导出器按主数据顺序解析允许初始播放的本地 Ogg Vorbis 音频。
文件按内容摘要复用，清单保留曲名、署名与时长。手动解锁项保持锁定。
首次挂载显示第一首的元数据，用户点击播放或选曲后才启动音源。
各关卡使用单个 `azure.audio-source`，切曲时更新资源引用。
脚本读取实际播放位置更新进度，处理暂停、恢复、静音、随机和单曲循环。

### 场景输入复用

同一源工程连续编译时，可给 `augment_package.py` 指定 `--scene-cache`。
参数指向项目产物目录与 Unity Assets 之外的文件，例如本次运行目录的 `tmp/scene.data`。
[场景输入缓存](../../tools/importers/unity/unity_input_cache.py)保存原始文档序列，采用 JSON 编码。
每次读取原场景，校验场景内容、解析器和缓存内容的摘要。
摘要变化时重新解析。预制体展开、组件绑定、运行时表、资产注册和发布清单每次独立生成。

### 装饰切换

启用 `inventory` 的 `equipment` 表单后，编译器按主表枚举与组件引用绑定每种外观。
[组件解析](../../tools/importers/unity/unity_equipment_source.py)读取模型、显隐组、镜架和镜片、
蒙皮材质、主贴图和发光贴图。未关联的槽位、冲突的渲染器和缺失的外观会中止发布。
`preview` 指定初次展示的外观。有效的已存选择优先，预览不授予购买或剧情奖励。
每个常驻时段共享节点标识。静态外观用独立渲染器，角色外观挂在原有骨骼下。
[选择层](../../tools/importers/unity/unity_equipment_layers.py)把相互独立的选择组合到有上限的阶梯轨道中。
装饰变更与手持状态共享参数，保留基础动作、表情和其他槽位。

单独配置槽位的工程可用 `decorationControls` 列出可选项。
同一画布只采用一种装饰来源。
`rig` 按同一父骨骼下的源变换绑定刚性饰物。
独立网格的属性、索引和材质槽映射到角色模型，原独立实例保持隐藏。
选择器使用整数参数与阶梯式不透明度轨道，保留角色原有姿态和表情。
`null` 表示该槽不佩戴物件。

`skin` 从源组件的 `_skinDatas` 读取同网格材质的主贴图。
各外观共享几何与父变换，每次只激活对应渲染节点。
菜单项通过 `equip` 选择槽名及从一开始的序号。
导入器以保留的基础模型和控制器生成派生文件，重复更新沿用相同标识。

### 角色状态与道具事件

`uiPresentation.director` 把活动角色映射到源代码中的动作枚举、状态组件引用和 Animator 参数。
[动作编译器](../../tools/importers/unity/unity_actor.py)根据状态机确定片段和持续时间，
读取姿态切换、打招呼、告别、点击回应、阅读及书写动作。角色保留自己的动画图与退出时刻。
挂接物件的附加骨骼运动按角色片段的事件时间偏移，保留独立模型的原始时间轴。
桌面上多个动画实例按同一事件设置参数。手持和桌面渲染器通过道具事件互斥。

[运行时](../../tools/importers/unity/runtime_actor.lua)读取当前状态和每帧的动画事件。
计时器提供目标活动。每次手势后的间隔使用源组件基础时长区间的中值，并遵守各动作冷却。
[指针区域](../../tools/importers/unity/unity_interaction.py)按相机、图层与 `BoxCollider` 的八个角点计算。
阅读与书写各使用姿势首帧的投影矩形，位于 Canvas 控件下方，弹窗打开时停止接收角色点击。

### 工程主数据

`unity_project.py` 负责工程级主数据提取。它按 Build Settings 顺序登记所有场景，
扫描可寻址音频并按公开路径语义标记 `music`、`ambient`、`voice` 和 `sfx`，
再将 `MasterData` 目录下的 ScriptableObject 原始字段写入
`project-data.azluadata`。同目录生成的 `project-data-manifest.json` 记录场景入口、
连续 `next` 转场、音频数量和主数据数量，供运行时继续解析，不包含工程专用脚本。
五个 Unity 场景可以分别输出独立 `.azureproject`，场景表使用 Build Settings 的顺序，
运行时按索引加载入口并继续复用统一资产挂载。

### 业务主表与发布索引

`masterCatalog` 版本 1 通过 `tables` 声明源资产名和字段。
`enums` 指向工程内的 C# 声明，按名称读取整数、序号和别名。
导入器只读取声明数据，不执行源脚本。重复键、缺少的外键或不支持的表达式会中止编译。
`settings` 指定公开设置声明及排除的内部字段，`sequences` 声明分段音效。

[主表编译器](../../tools/importers/unity/unity_catalog.py)生成两份文件。
`master-index.json` 保留来源、枚举、资源摘要及未绑定项。
`master-runtime.azluadata` 将实际用到的表以 `datasets.master` 挂入画布脚本。
原始工程表、源文件路径及校验信息留在脚本数据预算之外。

装饰按外观、模型、槽位的稳定标识关联。条件表按枚举名连接。
窗景和声音分别连接环境。分段音效独立于循环音源。
同名音频按 GUID 区分，只有内容相同的音频可以共用发布文件。
本地化表保留源列和缺译情况。语音以准确的音源名称解析。

[剧情编译器](../../tools/importers/unity/unity_story.py)按源顺序保留同名命令。
分支在同一剧情组内定位，目标必须唯一。目标序号从 1 起算，源行号从 0 起算。
空组、缺失文本和未归组行进入索引。发布检查见[主表与运行时验收](../acceptance/unity-a1/phase6-master-runtime.md)。

[章节索引](../../tools/importers/unity/unity_novel.py)从分组类型和规则生成书架、语音候选与选项容量。
[剧情运行时](../../tools/importers/unity/runtime_novel.lua)逐行解释数据，单次推进最多读取 128 行。
对话、选择和结局分别保存到项目进度槽。记录保留已经走过的分支，恢复时先核对每个目标，
再重放持续布置。已播放的一次性音效保持静默，当前句从头播放。
[画布适配器](../../tools/importers/unity/unity_dialogue.lua)管理界面焦点、手动推进、自动播放与语音重听。
角色服务从控制器参数设置姿态、表情和视线，按声音播放状态开启或关闭口型层。
音量包络、音素权重和镜头特效需要独立能力与验证。

## 光照与动画

Lightmap 的线性 RGB 图集与 UV1 绑定在网格源材质。
设源缩放偏移为 `[sx, sy, ox, oy]`。
导出偏移为 `[sx, sy, ox, 1-sy-oy]`。
缺失 UV1、动态材质或遮罩槽冲突均产生诊断。
图集来源、索引与最终仿射参数进入清单。
烘焙渲染器表通过实例和组件编号绑定图集。
独立 UV 网格、缺少图集或无法定位的组件进入诊断。

### 烘焙时段

[时段编译器](../../tools/importers/unity/unity_scenarios.py)按来源和对象编号解析各组烘焙数据。
`lightmapScenarios[].variants[]` 列出时段名称、项目入口和关卡。
默认导出以首个时段作为 `project.azureproject` 的启动场景。
启用[常驻时段切换](#常驻时段切换)时，首个时段的独立入口为 `lighting-primary.azureproject`。
其余时段使用各自的 `lighting-*.azureproject`，共用资产挂载。

渲染器按标识匹配，彩色图集按源引用顺序取用。
静态合批网格先扣除场景烘焙表中的图集变换，再应用当前时段的变换。
普通 UV1 直接应用当前变换。
缺少 UV1 时，转换器从 UV0 生成独立采样坐标，钳制到图集边界并标记 `uv0-clamp`。

导入器按实际绘制的三角形检查钳制结果。
有效三角形在图集边缘退化时，该渲染器仅在对应时段标记 `ambient-fallback`。
表面纹理和几何保持原样，间接光由照度体积或环境光提供。
已有导出可用[光照贴图检查](unity-material.md#已导出场景的光照贴图)核对。

每个时段的 `coverage` 分列总数、未分配项、成功绑定项、回退项与未解析项。
未分配索引和零面积区域计入 `inactive`。
发生回退时，`ambientFallback` 记录渲染器数量。

时段系数与场景探针共享位置及四面体时，导出各自的照度体积。
场景灯光按标识匹配颜色、强度和半径。
每个入口用 `renderEnvironment` 引用所属时段的天空反射图。
全局天空将六面图重采样为 2∶1 等距柱状全景，局部探针保留六面图。
反射图按内容复用，来源、颜色空间与输出投影写入时段记录。
入口选择离散烘焙结果，混合范围保留在清单中。

独立 Player 的 `--check-project` 检查全局环境投影，并逐个校验关卡与 glTF 文件。
启动阶段已通过完整加载的模型按规范化路径复用。
设置 `AZURERENDER_DECODE_WINDOW=1` 后，其余模型最多由四个工作线程并行检查。
诊断仍按资源顺序报告。

大批时段复用图集时，可设置 `AZURERENDER_SCENE_IMAGE_CACHE_MIB`。
取值为 1 至 512 MiB，默认关闭。
[解码缓存](../../src/assets/GltfSceneImageCache.hpp)按完整图像内容复用像素，随本次检查释放。

### 光照探针与后期

规则等距探针按原坐标写入二阶 `AZIV0002` 辐照度资源。
非规则探针使用源文件保存的有限四面体。
编译器在规则格点以重心坐标插值全部 27 个球谐系数。

源文件同时提供边界三角形与 `m_HullRays` 时，两个采样路径共用[边界插值器](../../tools/importers/unity/unity_probe_hull.py)。
每个边界三角形与一个有限四面体相邻。
编译器沿三个顶点各自的射线移动三角形，求出外侧格点与三角形共面的位置。
格点在三角形内时，以该位置的重心坐标插值当前时段的球谐系数。

网格每侧增加两格，内部格点保留原系数。
沿射线插值得到的位移在一格以内时，探针权重为一。
一至两格之间线性过渡到环境光。
缺少边界面或射线时，只保留原网格与原有有效范围。

`sampling.validCells` 统计权重大于零的格点。
启用边界插值时，`interiorCells` 与 `hullCells` 分列内部和外侧的有效格点。
`hullFaces` 记录参与采样的边界面数量。

反射探针记录捕捉点、影响盒与环境图像。
直接绑定的 PNG 或 JPEG 采用 2:1 等距环境图。
烘焙表按探针引用配对。图像布局和色彩空间见[反射探针导入](unity-reflections.md)。
分级资源 `AZLUT001` 保存完整查找表。
关卡的 `lutContribution` 保存有效贡献，范围为零至一。
Volume 类型通过程序集限定名称、标准程序集脚本编号或 C# 源类型识别。
组件、配置与效果分别核对类型，显示名可自由更改。
缺失四面体的非规则探针和超出原生体积上限的反射探针进入诊断。

第一个有效局部体积之前的全局配置合并为关卡默认值。
从该体积开始，后续全局与局部配置按源优先级依次生成[后期体积](../runtime/post-process-volumes.md)。
编译器合并父子变换，保存碰撞体中心、盒体半尺寸或球半径。
盒体支持世界轴对齐、坐标轴互换和镜像。球半径按三个轴中的最大缩放计算。
旋转后偏离坐标轴的盒体、多个碰撞体及同一场景的多份独立 LUT 进入诊断。
局部体积共用一份 LUT，各自控制贡献权重。

关卡默认调色轮先合并全局 Volume 的四分量参数，再按 Unity 的线性色度和亮度求各通道偏移。
运行时体积先转换各自的调色轮，随后按相机位置和时间混合原生通道。
原生层使用 `gradeLift`、`gradeGamma` 与 `tint`。
乘色补偿暗部提升造成的斜率变化，越界通道限幅并进入诊断。
原生运算位于显示线性空间，色调映射顺序及高光裁剪会影响最终颜色。
参数转换依据[Unity 的调色预处理](https://github.com/Unity-Technologies/Graphics/blob/master/Packages/com.unity.render-pipelines.core/Runtime/Utilities/ColorUtils.cs)。

### 动画与角色

[动画绑定](unity-animation-binding.md)按最近的 Animator 组织网格。
Humanoid 角色在同一模型中共享骨架和控制器。
动画通过 glTF 通道保留源关键帧和切线。
位置、四元数、缩放与形变权重使用独立采样器。
独立分量曲线按原始切线合并，保留关键时刻的并集。
欧拉曲线按 Unity 旋转顺序转换为四元数。
采样器在区间四分点核对角误差，细分阈值为 0.08 度。
纯常量矢量轨道采用阶梯插值。
混合轨道在转折前加入一个相邻可表示的单精度时刻，保留其他分量的连续切线。
附加层声明实际写入的形变索引。
基础层事件保留时间、参数及原始次序。
专属附加层事件进入来源清单。
单层控制器写为第六版动画图。
多层控制器写为[第七版动画图](../../schemas/animation_graph_layers.schema.json)。
每个附加层拥有独立的状态、转场、混合方式和遮罩。
状态直接引用同模型中的片段索引。
条件边保留参数类型、比较和混合时长。
无附加条件的退出时刻转场进入时间线。
条件边可声明退出时刻与目标起点。循环状态的归一化退出时刻小于 1 时，按源片段时长逐圈检查。

## 覆盖范围

| 可验证输入 | 边界 |
| --- | --- |
| 第九版及以上 Mesh 顶点流 | 输入使用可读顶点与索引数据。压缩专用网格与模型导入器子资产需要独立适配器。 |
| 可寻址的 Transform 曲线 | 支持独立分量、常量转折和六种欧拉顺序。加权切线及压缩轨道需要额外转换。 |
| 控制器与变换遮罩 | 嵌套层级保留状态路径，支持默认入口、条件入口、子状态机退出与无动作状态。BlendTree 需要额外适配。 |
| Humanoid | 文本 Avatar 提供语义骨骼、局部轴和限位。肌肉求解为局部骨骼旋转。手足目标单独采样，脚本 IK 由运行时调用方处理。 |
| 全局后期与烘焙探针 | 当前导出启动配置。非规则采样需有效四面体，动态区域混合保留来源诊断。 |
| 普通线性光照图集 | 当前绑定 PNG 彩色图集。方向图、阴影遮罩及压缩光照编码保留来源诊断。 |

`unity-import.json` 保存生成器版本、输入和输出摘要。
第二版生成器在网格绑定中列出材质槽、骨架、形变和片段计数。
同一角色的各部件共享 `node` 和 `mesh`，通过 `meshNode` 区分。
片段统计按模型资源去重。
`controllerCoverage` 按源文档标识统计状态与过渡，在各层分别列出运行时状态数和边数。
同一条 Any State 过渡展开到多个运行时状态时，源过渡只计一次。
各项诊断关联源相对路径与对象标识。
资产依赖以项目内挂载或内嵌数据交付。

[导入测试](../../tests/importers/unity/test_unity_import.py)读取真实输出缓冲。
展品场景验证预制体、材质、UV1、探针、分级与后期。
机械指示器验证蒙皮、形变曲线和五层控制器。
测试另覆盖目录移动、重复转换和错误后的目录状态。

## 只读审计

[格式审计](../../tools/importers/unity/audit.py)仅读取来源并汇总数量。
命令采用相同的工程目录识别规则。
结果包含格式、对象类型、引用状态与结构指标。
按 `--output` 写入工程外的新文件。
审计输出保留汇总计数，原始资产和标识保留在来源工程。

```powershell
python -B tools/importers/unity/audit.py tests/importers/unity/fixture
```

同文件引用按文件内对象表核对。
外部文本引用用 GUID 定位文件，再核对 fileID。
导入器元数据中的显式编号与标准主对象约定分别计数。
标准渲染管线程序集的已知脚本编号单独计数。
未知子资产编号需要独立清单才能核实。
可映射字段数反映输入结构，实际导入结果见生成清单。
