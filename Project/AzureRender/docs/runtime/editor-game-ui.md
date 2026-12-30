# 项目编辑与游戏表现

> 文档类型：运行时说明
> 状态：生效
> 更新日期：2026-12-31
> 适用范围：Windows 编辑器与 Player
> 源码入口：`src/editor/`、`src/runtime/PresentationRuntime.*`、`src/render/GameUiRenderer.*`

## 打开与编辑项目

完整制作步骤见[从空关卡制作并发布游戏](../tutorials/editor-first-game.md)。顶部菜单为 File、Edit、View、Tools、Help。工具栏组织保存、变换、运行与构建。状态栏显示项目、关卡、未保存状态与进度。

九个面板使用稳定标识停靠。View 显示面板与恢复默认布局。用户配置位于 `%LOCALAPPDATA%/AzureRender/editor`。`workspace.json` 保存版本、可见性与停靠文件完整性摘要。

字体使用 Noto Sans CJK SC，正文为 14 逻辑像素。100%、150%、200% DPI 从基础样式计算尺寸。紧凑布局收起左侧创建区，中间视口保持至少 480×270。界面颜色按交换链格式保持正确的 sRGB 显示。

Content Browser 以资产数据库和场景资源为数据来源。Directory、Search assets 和 Type 可组合筛选。Import / Create 展开制作操作，列表与 Grid 展示资源。Console 支持等级、搜索、复制与节点定位。

使用 `AzureRender.exe --editor-project <project.azureproject>` 打开项目。公开示例位于 `assets_public/gameplay/project.azureproject`。基础 `.azscene` 项目与 JSON 关卡均可编辑。

资源浏览器接受 glTF 或 GLB 文件路径。导入任务复制模型与相对依赖，验证候选资源后提交。进度与取消按钮显示当前状态。取消和失败保留有效场景。

导入结果显示顶点、关节、材质和动画片段。片段列表包含名称、索引和时长。受损模型和缺失依赖通过 Console 定位。

双击资源可放置对象，也可将资源拖入视口。层级中按 Ctrl 可多选。复制、删除、重命名和组件字段编辑进入操作历史。Ctrl+D 复制，Delete 删除，Ctrl+Z 撤销，Ctrl+Y 重做。

Details 根据反射字段提供角色、刚体、脚本、动画、音频和界面属性。字段类型和数值范围在提交时校验。Ctrl+S 保存项目关卡。渲染参数、组件、原生节点和 Prefab 实例覆盖随关卡保存。

相机、交互、收集物、门、检查点和任务状态均可配置。整数计数按整数提交。资源字段使用资产列表，相机目标使用节点列表。角色和刚体使用各自的物理节点。

动画图的语义状态和片段索引须与模型匹配。相机距离和俯仰上下界须构成有效范围。引用和兼容性在候选提交前校验。失败候选保留场景与撤销历史。

在资源浏览器填写实例身份，再选择 Prefab 放置。实例节点、资源和灯光使用稳定身份展开。撤销和重做同步恢复实例来源与覆盖。空节点用于相机、界面和触发区域。

空关卡显示可编辑视口。导入并放置模型后显示关卡内容。实例身份应保持唯一，长度最多为 128 字节。

## 动画预览与玩法调试

Animation Preview 显示语义状态、循环和片段索引。选择状态后设置时间与淡化时长，点击 Preview pose。预览按运行时动画契约进入视口。Clear preview 释放预览，Set initial semantic 保存初始状态。

Gameplay Debug 提供碰撞和相机叠加开关。盒体按旋转、缩放与半尺寸显示，角色显示胶囊。运行时列出速度、落地状态与相机遮挡距离。交互目标和脚本诊断提供节点定位入口。

## 运行与输入

主工具栏提供 Play、Pause、Resume、Step 和 Stop。Ctrl+P 启动或停止运行。Play 从当前编辑内容创建独立 World。暂停时 Step 推进一次 60 Hz 固定步。

运行时组件和关卡使用运行 World。停止后显示编辑内容，编辑历史继续可用。运行期间编辑面板按启用条件锁定。

视口获得焦点时接收 WASD、Shift、Space、E 与相机鼠标输入。Esc 释放视口输入与鼠标捕获，点击视口获取焦点。文本与交互控件由界面焦点处理。

Console 显示脚本、关卡和表现资源的错误。修改 Lua 文件后进行受控重载。失败重载保留有效脚本，运行错误隔离对应回调。Player 使用 P 暂停或恢复，O 推进一次暂停步。

## 组件与接口

| 组件 | 字段与行为 |
| --- | --- |
| `azure.animator` | 状态图、实体时钟、淡化、配置驱动与 Morph，使用版本 3 |
| `azure.third-person-camera` | 跟随目标、距离、俯仰、肩偏移与遮挡参数，使用版本 1 |
| `azure.audio-source` | `asset`、`loop`、`autoplay`、`volume` 和 `enabled` 控制声音 |
| `azure.audio-mix` | `master`、`gain` 和 `muted` 控制同一实体的[输出增益](audio-format-import.md#编辑与生命周期) |
| `azure.game-ui` | `asset` 指向 RML 文档，`enabled` 控制界面 |

动画图版本为 1，包含 `initial`、`states` 和 `transitions`。状态指定 glTF 动画索引。条件转换读取布尔参数，切换状态重置播放时间。公共示例的 idle 与 run 使用两种动画节奏。

角色渲染器按节点身份采样各资源的独立姿态。相同资源共享骨架、片段和原始网格，各实例保留自己的时钟、混合、头部基底与 Morph。配置与验收入口见[独立动画与第三人称控制](third-person-animation.md)。

miniaudio 提供设备输出和离线混音。声音随实体、组件和关卡生命周期释放。暂停保留播放游标，恢复继续播放。无设备环境记录诊断，并使用离线混音。

Lua 的 `self:audio_play()` 播放当前实体音源，`self:ui_text(id, text)` 更新界面纯文本。这两个接口遵守回调和初始化事务。失败初始化的副作用保持隔离。

## 游戏界面

需要结束动画或确认存档的退出按钮可绑定项目动作。脚本完成确认流程后，在更新回调中提交[退出请求](scripts-gameplay.md#退出请求)。编辑器中调试该动作时，编辑器窗口保持打开。

RmlUi 负责文档布局、字体、文本与事件。GameUiRenderer 通过项目 RHI 创建几何、纹理和管线，并在公共后处理合成阶段绘制。Player 的链接边界为运行时与渲染模块。

文本节点可以用 `data-initial-text` 指定挂载时的初值来源。
宿主在第一次绘制前用 `GameUi::initializeText` 填充纯文本。
未绑定的键保留文档内容。含有子控件的容器保留原结构。
脚本调用 `self:ui_text` 后，后续绘制使用脚本写入的值。

```html
<span id="date" data-initial-text="local-date"></span>
<span id="time" data-initial-text="local-time"></span>
```

Player 读取一次会话时钟，同时生成日期与时间。
`local-date` 使用 `YYYY/MM/DD` 格式，`local-time` 使用 24 小时制 `HH:mm`。
Unity 导入器为 `uiPresentation.clock` 指定的文本控件写入这两个键。
时钟的后续刷新由项目脚本负责。

按钮的 `data-action` 对应项目输入表中的动作名称。点击在下一个固定步产生一次按下沿，脚本通过 `self:pressed` 接收，与物理按键共用玩法处理。宿主处理全局的 `pause` 与 `restart`。
只由界面触发的动作在项目输入表中使用空按键数组。

分层场景使用 [`regions` 指令](../architecture/layered-2d.md#热区坐标)在对话控件下方放置跟随场景的点击区域。
`ui-region:<id>` 保留给当前场景中的热区。RmlUi 按实际边框和遮挡关系决定命中，移出原控件后释放可取消点击。
脚本可用 `self:pressed("ui-region:inspect-beacon")` 检查动作边沿。
[探索模式](visual-novel.md#视口热区)将此动作绑定到剧情分支。

表单可用 `data-action-on-release` 提交指针操作的最终值。按下时，系统从命中元素向上寻找首个声明该属性的元素。
松开时，只要该元素仍在当前文档中、可见、可用且动作名称保持一致，即使指针移出元素也会提交。
同一元素在这次操作中已经派发相同动作时，松开不再重复派发。
控件可同时用 `data-action-on-blur` 处理键盘修改。失焦是独立事件，脚本按已保存的值检查是否需要写入。

```html
<input id="intensity" type="range" min="0" max="100" step="1" value="75"
       data-action-on-release="apply-intensity" data-action-on-blur="apply-intensity"/>
```

[界面输入测试](../../tests/GameUiTests.cpp)覆盖轨道点击、拖动、控件外松开、重复松开、禁用、隐藏和替换控件，以及普通按钮的点击行为。

Lua 使用 `ui_value(id)` 和 `ui_set_value(id, value)` 读写表单值，使用 `ui_visible(id, visible)` 切换元素显示状态。托管脚本使用同一组宿主操作 `UiValue`、`UiSetValue` 和 `UiVisible`。
RML 的 `body` 可通过 `data-action-on-escape` 指定项目动作。每次按下 Escape 产生一次动作，长按的重复事件被忽略。文档在项目输入表中登记该动作，脚本用 `self:pressed` 处理逐层返回。

Lua 使用 `self:ui_focus(id)` 将焦点交给当前文档内可见的控件，托管脚本使用 `UiFocus`。脚本可以在同一次回调中先切换容器显示状态，再将焦点交给目标。目标标识必须存在，且目标及其上层容器须可见。

Lua 使用 `self:ui_class(id, name, enabled)` 切换文档元素的样式类，使用 `self:ui_reset_scroll(id)` 将滚动容器移到起点。托管脚本使用 `UiClass` 和 `UiResetScroll`。两项操作按当前活动文档解析元素标识。

编辑器播放时，点击游戏界面可将键盘输入交给播放视口。视口接收输入期间，Tab、Enter、空格及文档登记的 Escape 动作由游戏界面处理。表单和显式配置了方向导航的控件接收对应的方向键。

二维分层界面与场景覆盖界面共用字体别名 `AzureGame`。
绑定到普通 RML 的对话框可直接使用该别名。

单行和多行文本使用 UTF-8。RML 加载期间，行内字体路径可相对于文档目录解析。

适配层支持纹理、字体、预乘透明、矩形裁剪和矩阵变换。文档使用这些能力构建界面。窗口尺寸与显示密度传给 RmlUi，编辑器将鼠标坐标转换到视口像素。
界面片元着色器使用标准 sRGB 传递函数解码颜色，再在线性空间使用预乘透明度混合。

图片路径由 RML 文档或 RCSS 样式表所在目录解析。
宿主通过当前资产数据库解析 `assets:/` 等挂载路径。
文件解码输出直通 Alpha，上传时预乘一次。
RmlUi 生成的字形和顶点颜色直接沿用预乘值。

RmlUi 6.3 的 `rgba` 四个整数通道均为 0 至 255。
元素 `opacity` 的范围为 0 至 1。
纹理加载失败时，诊断记录来源，绘制跳过该图层。
缺图占位尺寸为 1×1，显式布局及其他控件继续生效。
详见[透明合成验收](../acceptance/a2-game-ui-composition-2026-12-28.md)。

GPU 对象按在途帧延迟回收。交换链重建和退出在 GPU 空闲后销毁界面资源。高级裁剪蒙版、滤镜和图层属于后续适配能力。

## 自动验收

Player 验证端点的 `game-ui` 输入域支持按元素标识点击可见交互控件。
验证端点按控件边框中心的像素查询命中元素。
从该元素向上查找的首个交互控件须与目标一致。
文字和图标可由所属按钮接收点击，独立的子控件单独接收点击。
遮挡、隐藏、禁用及正在拖动时，点击请求失败并保留原有手势。

独立 Player 的本地固定步验证脚本可在 `game-ui` 中提交屏幕指针状态。启用远程控制通道时，此入口关闭。
`x` 和 `y` 使用渲染视口左上角为原点的整数像素，必须位于视口内。一次事件包含坐标和 `down`，不接收控件标识。
按下后保持指针，后续帧可改变坐标。释放后恢复窗口输入。响应的 `owned` 表示输入时坐标下有交互控件。
[坐标回放](../../examples/visual-novel/tests/check_exploration.py)同时检查实际动作引起的剧本状态和画面。

```json
[
  {"op":"input","domain":"game-ui","event":{"action":"pointer","x":741,"y":200,"down":true}},
  {"op":"wait-frames","frames":2},
  {"op":"input","domain":"game-ui","event":{"action":"pointer","x":741,"y":200,"down":false}}
]
```

长列表支持先滚动后点击。滚动请求调用 RmlUi 的父容器滚动接口。
响应包含目标标识和滚动后的边框坐标，依次为左、上、宽、高。
滚动保留键盘焦点。随后发出的点击请求独立核对命中。

```json
[
  {"op":"input","domain":"game-ui","event":{"action":"scroll-into-view","target":"catalog-last"}},
  {"op":"input","domain":"game-ui","event":{"action":"click","target":"catalog-last"}}
]
```

焦点位于表单时，`character` 接收 Unicode 码点，`key` 接收物理键值及按下或抬起状态。
请求通过与窗口输入相同的 RmlUi 处理及项目动作回调。

### 列表与遮挡复验

[控件测试](../../tests/GameUiTests.cpp)覆盖 100%、150% 和 200% 三种密度。
批次 11810 的末项滚入视口后仍被无宽度约束的滚动条遮挡。
夹具为滚动条指定 8dp。批次 11817 和 11820 分别通过 Release 和 Debug 复测。

批次 11830 在 Release 下通过六项检查，包含模块边界、界面渲染和脚本 Player。
[跳跃列表](../../tests/python/test_script_player.py)在滚动后检查角色着地，再点击按钮并核对离地与高度变化。
房间批次 11828 通过同一输入域完成窗景购买和取消。

`--editor-actions <json>` 执行按帧排序的生产编辑命令。
Windows 宿主按 UTF-8 解析命令行路径，文件名可包含中文和空格。相对路径以启动工作目录为基准。
动作文件无法打开时，诊断中包含请求的文件路径。
`--runtime-report <json>` 输出操作耗时、运行步数、切关、错误恢复、动画帧与界面绘制统计。

```powershell
python tests/python/test_editor_workflow.py --executable build/ninja-msvc-debug/AzureRender.exe --project assets_public/gameplay/project.azureproject
python tests/python/test_game_presentation.py --executable build/ninja-msvc-debug/AzurePlayer.exe --project assets_public/gameplay/project.azureproject
```

编辑任务验证导入、编辑、历史、保存、运行、脚本修复、切关和停止。图像任务比较实际状态动画与界面合成。单元验证覆盖导入取消、Prefab、基础项目兼容、混音与资源退休。

游戏呈现回放在一份隔离工程中依次验证三种状态。
各轮从同一份关卡原文设置动画和界面，复用本次回放的资产缓存。
源工程的缓存留在原目录，回放收据记录工程副本数。

`build` 命令接收 `install`、`output` 和可选 `replace`。`wait-build` 按帧等待异步构建，并检查发布结果。自动化任务完成后结束烟雾运行，完整流程见 [Windows 游戏发布](game-publishing.md)。

`level` 请求切换至 `value` 指定的关卡。`wait-level` 按帧等待该关卡提交。加载失败使自动化命令报错，后续命令在就绪后执行。

`component-add` 和 `component-field` 使用生产组件命令。`prefab` 接收 `asset` 与 `instance`。`node` 和 `place` 可指定稳定节点身份。`select` 接收 `id` 或 `indices`，`reload` 重开保存内容。

`import` 的可选 `key` 为后续放置登记资源。`place` 的 `resource` 选择该资源键。`preview` 接收状态、时间、前一状态与淡化时长。`debug-overlay` 的 `enabled` 控制调试叠加。

空关卡制作验收使用以下入口。输出目录应为空，构建时提供 Release 安装树。

```powershell
python tests/python/test_editor_playable.py --executable build/ninja-msvc-release/AzureRender.exe --output build/u1/authoring --install build/ninja-msvc-release/release-gate/install-moved
```

## 来源与许可

编辑器字体来自 [Noto CJK](https://github.com/notofonts/noto-cjk)，采用 SIL OFL 1.1。字体与许可进入安装树和安装清单。界面组织参考 UE 编辑器，项目使用 Dear ImGui 实现控件与布局。

[RmlUi 6.3](https://github.com/mikke89/RmlUi/tree/6.3) 使用 MIT 许可。[miniaudio 0.11.25](https://github.com/mackron/miniaudio/tree/0.11.25) 采用 MIT-0 许可。字体来自 RmlUi 6.3 示例，LatoLatin 使用 SIL OFL 1.1。

本地 Vulkan 适配依据公开 RenderInterface 实现。资源由宿主分配器和在途帧管理。公开音效由项目生成，模型与动画由项目公开测试资产派生。许可证进入安装清单。

## 原生滚轮

Player 将原生滚轮交给指针下的游戏界面。滚动容器在上下边界继续持有滚轮，面板关闭后由宿主处理。编辑器播放预览的可见指针由视口派发滚轮，捕获指针由游戏相机处理。

[主线回放收据](../acceptance/p6/evidence/2026-11-26/native-game-ui-wheel.json)

[主线界面输入验收](../acceptance/p6/evidence/2026-11-28/game-ui-focus-mainline.json)记录独立 Player 和编辑器视口的按键回放。
