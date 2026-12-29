# 循环选择的编辑器制作验收

独立项目提供两个选择。按 1 进入回顾场景，按 R 返回选择。
返回后可再次回顾，也可按 2 进入结局。
三个界面均使用项目内的文本和输入映射。

## 制作操作

在脚本组件上附加 `choice.lua`，保存选择场景。
从脚本面板定位资源，用文本编辑器修改结局的目标场景。
刷新内容目录，检查资产指纹并重新加载 Lua。
修改控制对象名称后保存，重开项目再核对脚本引用和指纹。

## 玩家回放

批次 `2553` 复用安装批次 `2530` 的编辑器与 Player。
基线按 2 进入 `draft`，修改后的分支进入 `archive`。
两次回放分别输入 1、R、1 和 1、R、2。
最终场景为 `echo` 和 `archive`，两者场景版本均为 4。

回放核对输入数、界面绘制、脚本错误和进程退出后的资源计数。
自动结果适用于独立制作项目。
[收据](results.json) · [操作与运行报告](verification.zip)

## 挂载根目录刷新

内容浏览器按挂载名查询根目录，按相对路径查询子目录。
批次 `2552` 复现了刷新资产根目录时拒绝空相对路径的问题。
批次 `2557` 在候选编辑器中刷新根目录并找到剧情脚本。
导航、资产打开和目录规模三项检查及原生导航回放通过。
[根目录复验记录](mount-root.zip)

## 临时装饰布置

在编辑器中打开回顾场景，用立方体预设制作桌上的书。
设置名称、位置和尺寸，保存后重开并按对象标识定位。
菜单场景的文件摘要保持一致。

批次 `2562` 在 Player 中验证三条路线。
进入回顾时，书本在保存的位置可见。
返回菜单后，场景中没有该对象。
再次进入回顾时，同一对象在原位置可见。
[装饰收据](temporary-prop/results.json) · [三条路线的报告](temporary-prop/verification.zip)

## 复验

从引擎目录运行下列命令。
`$install` 指向候选安装树，`$output` 为任务内的新目录。

```powershell
python -B tests/python/test_editor_story_choice.py --install $install --output $output
$project = Join-Path $output '小剧场/project.azureproject'
python -B tests/python/test_editor_story_prop.py --install $install --project $project --output "$output-prop"
```

[主线批次 2558](main-verification.json)在 Release 安装树核对脚本刷新前后的资源指纹、重开后的脚本引用和三次 Player 启动。修改前进入草稿，修改后可选择再次回顾或进入结局。

[主线批次 2565](main-mount-verification.json)覆盖 Release 和 Debug 的内容导航、资源打开和目录规模检查。Release 编辑器刷新根目录后可定位剧情脚本，并通过目录树、面包屑及资源打开回放。

[主线临时装饰回放](temporary-prop/main-verification.json)使用同一安装树和制作项目验证保存、重开和三条 Player 路线。批次 2573 为加载场景后的帧响应预留 30 秒。

## 剧情环境声

在小剧场更换环境声音轨后，进入回顾场景会播放新音轨，返回菜单会释放音频文件。移动音轨、保存并重开项目后，场景保留同一资源标识。参见[复验步骤](ambient/README.md)和[主线批次 2581](ambient/main-verification.json)。

## 角色点击回应

[计时回应制作](reply/README.md)记录七语字幕的校样、编辑和重开。主线安装树通过原字幕、改字、截断音源及重绑四轮回放，23 张字幕截取图逐像素匹配来源归档。参见[主线收据](reply/main-verification.json)。

## 动画发声时点

[动画制作验收](motion/README.md)记录发声帧调整、剪辑选择、撤销及重做。[主线回放](motion/main-verification.json)使用同一安装树及制作项目，逐帧核对首次进入和再次进入时的测试音播放次数。

## 窗景截止与声画配对

[窗景制作验收](window/README.md)覆盖截止时间修改、已有解锁及画面音源重导入。主线以同一制作项目执行五次 Player 回放，比较四种时限与授权状态，并验证五次选择中的背景像素和音源播放次数。[主线收据](window/main-verification.json)保存实际进程时间、资源及脚本摘要。

## 装饰制作

[杯子购买与装备](decoration/README.md)记录编辑器保存重开和三个主线 Player 的点数、持有与装备回放。

[剧情杯子解锁](decoration/README.md#对话完成后的杯子解锁)覆盖中途退出、读完解锁及重开后的同类换装。

[无台词动作等待](story-commands/README.md)记录独立制作项目的三秒等待、一秒编辑、撤销与重开。

[等待对象交互](story-commands/README.md#等待对象交互)记录正常点击、对象信号和重开存档的发布包回放。

## 真实角色动画

第五组闲谈的角色叠加、原控制器对照和房间装配命令见[看向企鹅的角色动画](penguin/README.md)。

角色开关窗时，窗扇、窗框与椅子的事件时点和装配方法见[开关窗动作](window-props/README.md)。
