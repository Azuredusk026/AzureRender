# 从空关卡制作并发布游戏

> 文档类型：使用教程
> 状态：生效
> 更新日期为 2026-12-20
> 适用于 Windows x64 编辑器、Manny 示例与独立 Player

## 准备环境与空项目

准备 Windows、Vulkan 驱动和 Release 引擎安装树。源码制作工具需要 Python 3.11+。构建方法见[构建复现说明](../runtime/build-reproducibility.md)。安装树包含字体、着色器、DLL 和许可。

先按[本机资源说明](../../projects/Core3CShowcase/README.md#本机资源)导入 UE5 的 Manny。以下命令会在空目录创建关卡，并准备主角、向导、脚本、动画图和 Prefab。

```powershell
python tools/cli/assets/create_editor_tutorial.py --output "D:/Games/My Exploration"
& "D:/AzureEngine/bin/AzureRender.exe" --editor-project "D:/Games/My Exploration/project.azureproject"
```

起始关卡的节点与模型资源数为零。Content Browser 中保留了主角、向导、收集物和平台关卡。创建项目时会一起复制预制件依赖的模型、动作图和脚本。

本页截图取自完成后的探索关。刚建好工程时，Outliner 里还没有对象。

![工作区与制作入口](../media/editor-workspace.webp)

## 使用安装版创建模板项目

从安装树根目录打开内置检视项目。

```powershell
./bin/AzureRender.exe --editor-project ./share/AzureRender/assets_public/scene_inspector/project.azureproject
```

从 `File → Projects...` 打开项目入口。
选择 `Scene inspection` 或 `Playable game`。
填写名称与父目录，点击 `Create project`。

目标应为父目录下尚未存在的新子目录。
后台创建完成后，工作区激活新项目。
有未保存内容时，按提示保存、放弃或取消。
项目入口细节见[项目工作区](../runtime/project-workspace.md)。

制作空场景时，先选中模板中已有的根对象。
按 Delete 清空对象，Ctrl+Z 可恢复模板内容。
空场景中，大纲 Add 创建并选择根对象。
选中对象后，Add 创建其子对象。

## 认识工作区

顶部工具栏提供 Save、Move、Rotate、Scale 和运行控制。右侧 Scene Outliner 选择对象，Details 编辑组件。底部 Content Browser 浏览资源。左侧 Tools 或顶部 View 菜单显示工具面板。

按住右键进入环视与六向漂浮。
WASD 移动，Q/E 升降，Shift 加速。
右键期间滚轮调整漂浮速度。
释放右键、Esc 或失焦后恢复常规输入。

单击大纲选择对象，双击或 F 将镜头对准选择。
非导航状态下，W/E/R 切换移动、旋转和缩放。
操纵器端点可拖动，文本框按键由控件处理。
具体参数与焦点规则见[视口导航](../runtime/viewport-navigation.md)。

![默认停靠布局](../media/editor-workspace.webp)

## 查看和放置模型

在 Content Browser 中搜索 `manny`。`manny.glb` 是主角，`manny-guide.glb` 是蓝色向导。创建工具已将这两个文件和 `cube.gltf` 复制到新项目的 `assets` 目录。

手动制作时，可从 Import / Create 选择 `assets_public/exploration/.azure/manny/assets/` 中的对应文件，点击 Import。

导入结果显示顶点、关节、材质和片段信息。
资源行显示 Ready 后，双击模型打开预览。
将模型拖入视口，或使用右键放置操作。
搜索、类型与目录共同筛选记录。

目录导航和基础创建见[内容导航](../runtime/content-navigation.md)。

![资源搜索与类型筛选](images/assets.webp)

## 配置角色、相机与碰撞

在 Import / Create 填写实例名 `hero`。从 Place Prefab 选择 `hero.azureprefab`。同样放置 `guide`、三个 `collectible`、`door` 和 `checkpoint`。实例名保持唯一。

在 Outliner 选中 `hero:body`。在 Details 的 Name 输入中文名，点击 Save。位置使用米，旋转使用角度，缩放使用倍率。Reset Transform 设置位置和旋转为零、缩放为一。

| 对象 | 入口与配置 | 可观察结果 |
| --- | --- | --- |
| 主角 | Character 的 `controlled=true`、`speed=2`、`sprintMultiplier=2.5`、`forwardYaw=0`、`inertialMovement=true` | WASD 前向与动画一致，Shift 冲刺 |
| 相机空节点 | Add Component 选择 `azure.third-person-camera`，`target=hero:body` | 镜头跟随主角 |
| 地面立方体 | Position 为 `(0,-0.5,0)`，Scale 为 `(30,1,30)`，添加静态 RigidBody | 角色站在地面上 |
| 收集物 | Prefab 实例放在主角附近，调整 Interactable 的范围 | E 触发收集并更新任务 |
| HUD 空节点 | 添加 Game UI，`asset` 选择 `hud.rml` | 运行视口显示任务与操作 |

主角 Prefab 已将模型绕 Y 轴旋转 180 度，控制器使用零度前向偏移。`manny.json` 为主角选择步态，`idle.json` 让向导在原地待机。碰撞形状、相机上下界和资源引用提交时校验。Console 记录无效配置，当前关卡保持有效。

![角色选择与属性](../media/editor-workspace.webp)

## 预览动画与运行调试

从 View 打开 Animation Preview。选中主角，在 `gait` 状态下调整时间，点击 Preview pose。Clear preview 恢复编辑姿态。Gameplay Debug 可显示碰撞、速度、落地状态与相机遮挡。

点击 Play，点入视口后使用 WASD、Shift、Space 和 E。Pause 暂停，Step 推进一次固定步，Resume 恢复。Stop 返回编辑内容。Esc 释放视口输入。

![动画与运行视口](images/animation.webp)

## 保存与恢复误操作

Ctrl+D 复制选中对象，Delete 删除。Ctrl+Z 撤销，Ctrl+Y 重做。Ctrl+S 或 Save 保存关卡。关闭编辑器后以同一项目路径重开，核对中文名和组件。

关闭面板后从 View 恢复。拖动标签改变停靠位置。用户配置位于 `%LOCALAPPDATA%/AzureRender/editor`。View → Reset Layout 恢复默认布局，损坏配置触发诊断与恢复。

![停靠与恢复入口](../media/editor-workspace.webp)

## 设置与界面偏好

从 View 或左侧 Tools 打开 Settings。
搜索名称后查看当前值与获胜来源。
写入来源选择会话、用户偏好或项目设置。
修改值在下一帧边界生效。

Reset source 恢复该来源以下的有效值。
Save user preferences 保存用户层。
临时渲染覆盖保持关卡文档与操作历史。
默认布局的九个面板保持开启。

`editor.scale` 设置系统 DPI 的倍率。
`editor.compact` 控制紧凑布局。
`editor.camera.lookDegreesPerPixel` 设置视口转向灵敏度。
`editor.camera.orbitDegreesPerPixel` 设置环绕灵敏度。
项目渲染与游戏输入设置写入项目配置。
点击保存项目设置，关闭并重开后检查当前值。
完整类型与来源见[UI 和设置说明](../runtime/ui-settings.md)。

![探索关的设置面板](images/settings.webp)

## 批量编辑与恢复

菜单、快捷键与自动工具共享编辑服务。
连续拖动以一次撤销恢复起始值。
批量文档操作整体校验并形成一个历史单元。
失败保持文档、选择、脏状态与历史。

自动提案持有文档基础版本。
保存、重开或切换选择会使既有提案过期。
过期结果要求按当前版本重新生成或校验。
操作与错误定义见[编辑操作参考](../runtime/edit-operations.md)。

## 内容辅助与候选审阅

按[模型接入说明](../runtime/content-proposals.md)启动可选服务。
从左侧 Tools 打开 Console 面板。
选择场景或资产参数领域，并填写指令。
点击 Generate 后查看候选差异和诊断。

Apply 经生产服务应用合法候选。
Reject 保留当前制作内容，Cancel 结束请求。
场景候选可用一次撤销恢复。
文档版本变化后，按当前内容重新生成。

模型服务关闭时可继续人工编辑与 Play/Stop。
生成资产的来源随资产元数据保存。
固定响应的验证范围见[G9 验收](../acceptance/g9/2026-10-06.md)。

## 构建独立游戏

制作材质时，在内容浏览器打开 `Import / Create`。
点击 `Create material`，填写名称并选择类型。
PBR 和 Stylized 共用参数与贴图表单。
合法字段编辑立即发布到独立资产。

选择模型对象，在属性中展开 `Materials`。
为每个源槽位选择材质，或拖入材质资产。
点击 `Reset slot` 恢复该槽位的源材质。
保存场景后，Player 与发布包读取同一覆盖。

材质球预览使用实际参数与关联贴图。
材质表单的撤销与场景撤销各自独立。
源槽位身份和接口见[材质制作](../runtime/material-authoring.md)。

停止运行后点击工具栏 Build。Release engine directory 填写安装树根目录。Game output directory 填写独立输出目录。点击 Build Windows game，查看结果与耗时。

![游戏构建面板](images/build.webp)

也可使用以下命令。详细包结构与隔离验收见[Windows 游戏发布](../runtime/game-publishing.md)。

```powershell
python tools/build_game.py --project "D:/Games/My Exploration/project.azureproject" `
  --install "D:/AzureEngine" --output "D:/Delivery/My Exploration"
& "D:/Delivery/My Exploration/start-game.cmd"
```

输出包含 Player、项目、资源包、依赖与许可。将目录移动至含空格路径后运行。核对角色移动、冲刺、跳跃、交互和任务界面。游戏运行需要 Windows 与 Vulkan 驱动。

## 自动验收与边界

完整探索关卡的生产命令验收从本教程的空项目开始。它配置所有公开节点，覆盖撤销、保存、脚本恢复和构建。UI 验收独立注入 ImGui 鼠标与键盘事件。

```powershell
python tests/python/test_editor_playable.py --executable build/ninja-msvc-release/AzureRender.exe `
  --output build/u2/authoring --install build/ninja-msvc-release/release-gate/install-moved
python tests/python/test_editor_workspace.py --executable build/ninja-msvc-release/AzureRender.exe --output build/u2/workspace
```

验收报告记录实际耗时、构建结果与截图。人工实体键鼠复核需要可交互的前台窗口。公开资源遵守工程许可，私有素材按本机授权范围使用。

## 基础对象与层级菜单

在层级的创建菜单选择 Cube、Sphere 或其他预设。
节点右键菜单可以创建子对象、复制及删除。
重命名会定位到属性面板的名称输入框。
新对象自动选中，其祖先路径自动展开。

基础几何资源保存在项目生成目录。
Cube、Sphere 和 Capsule 带有对应碰撞形状。
Empty 用于组织层级，Torus 由用户配置碰撞。

在属性底部点击添加组件，可搜索名称和分类。
列表只显示尚未添加的组件，冲突项显示为禁用。
组件标题右键菜单提供移除操作。
支持启用状态的组件在字段中显示启用开关。

模型和预制体来源提供资源定位按钮。
预制体内部标识用于说明来源，按只读信息展示。
组件引用通过兼容列表、拖放或选取按钮修改。

## 外部文件与视口操作

从文件管理器将模型拖入内容区，可导入项目。
拖入视口会按鼠标位置放置模型。
拖到层级节点，会把模型放在该节点下。
多个文件逐项导入，任务面板提供取消入口。

选中层级或视口对象后，W/E/R 切换变换工具。
视口右键点击打开对象操作和创建菜单。
按住右键拖动使用相机导航。
文件管理器实体拖放结果在 P8 集中复核。

## 保存编辑器与项目设置

在设置面板选择编辑器偏好，可调整个人导航。
点击保存个人偏好，下次启动会恢复这些参数。
选择项目设置，修改渲染或运行参数后点击保存。
文件写入项目的 `config/engine-settings.json`。

设置值按界面所列的来源顺序覆盖。
启动时生效的参数需要重新打开程序。
场景的环境、曝光和灯光由环境及属性面板编辑。
项目设置会随发布包保存。

## 可选渲染能力

项目设置中的 `render.features.face-sdf` 控制面部特性。
`render.features.showcase-platform` 控制展示平台。
通用场景使用基础渲染，角色场景保留兼容默认值。
启用后可在环境面板编辑对应效果。

特性变更会重建相关 GPU 资源。
关闭展示平台会释放它的生成资源。
关闭 Face SDF 会停止专用纹理上传与采样。
资产中声明的文件依赖仍需完整。
