# 房间设置入口与显示选项

## 玩家操作

从房间右下角的齿轮打开设置。常规页提供窗口置顶，图形页提供窗口模式、窗口分辨率、垂直同步及前后台帧率。选择窗口模式后可打开分辨率下拉框。窗口模式与垂直同步各有两个选项，点击已选项保持当前值。帧率输入在离开字段时提交。齿轮在面板打开期间保持选中，右上角关闭和再次点击齿轮均返回房间。

## 画面依据

Windows 发行版的 `Evidence/OriginalGameCapture/original-graphics-settings.png` 记录了图形页，`original-day-room-1280.png` 记录了齿轮常态。两图的运行分辨率均为 1280×720，系统截屏保存为带边框的 856×511。程序对照采用客户区 (1, 30) 至 (854, 510)。

Recovery 的 `RightIcons/IconSetting_Button` 提供 112×112 的点击区域和 80×80 的图层。1920×1080 时，常态齿轮中央为 (1854, 922)。`UI_FacilitySetting` 的布局为 1210×891，背景图向上延伸 15 个逻辑像素。标题、标签、关闭按钮和显示选项使用房间字体。常规、图形及设置标签从七语本地化表读取。

## 装配契约

输入为房间线已安装显示控制器的普通房间。房间装配入口 `tutorial_camera_body stage --window-settings-inventory` 或其 `window_settings_room.install` 函数提供 `assets/display.lua`、`assets/timer.rml`、`room-display-window` 和已有显示动作。界面装配命令如下。

```powershell
python -B -m tools.npr_room.room_graphics_surface --room $displayRoom --output $candidate --inventory $storyInventory
```

`graphics-panel.rml` 与 `graphics-panel.rcss` 描述齿轮和设置窗口，`graphics-tabs.lua` 管理页签显隐。页签使用 `settings-tab-general` 与 `settings-tab-graphics`，窗口模式和垂直同步使用各自两项选择动作，分辨率使用 `settings-resolution-menu` 与四项选择动作。分辨率、帧率、垂直同步、系统菜单和存档继续使用输入项目的控制器。音频、公告、账户、制作人员、图形质量、分辨率缩放和恢复初始设置按各自的来源及可达操作核验。下拉列表的键盘导航、失焦收起、前后台帧率改变后的外观与图形重置弹窗仍待逐项复核。

`settings-interface-receipt.json` 记录输入文档、最终文档、控制器、项目和图像的摘要。复验使用 `test_graphics_surface.py`，参数为 `--player`、`--resources`、`--room`、`--references` 和 `--output`，`--source-controls` 检查双按钮及分辨率下拉选择。其中参照目录为 `Evidence/OriginalGameCapture`。

## 本机记录

批次 2824 在普通房间打开齿轮，切换至图形页，将后台帧率写为 25，再关闭面板。常态、打开状态的齿轮与发行版客户区均相差 (0, 1) 个截屏像素，相关系数分别为 0.7602 和 0.8155。此次回放使用单按钮模式选择的开发候选。

批次 2834 在双按钮、下拉列表及平铺底板的组合房间完成教学 22 段、第一章 10 段语音和编辑器剧情预览。三档分辨率的笔记及待办图标共六组常态位置偏移均为 (0, 0)。同期笔记 Player 完成编辑、存档和重开。设置 Player 首次启动停在过渡关卡，单独的笔记预览启动请求超时。各自复跑按实际报告登记。独立通过的截图和报告位于 `assets_private/npr-room-ui/validation/combined-2834/`。

批次 2840 从正常启动的共用 Player 打开图形页，实际客户区和渲染截图均由 1280×720 切换到 1600×900，再恢复 1280×720。窗口存档为 `[1,0,0,false]`。重复选中垂直同步保持原值，关闭后存档为 `[1,false]`。后台帧率输入 25 后离开字段，存档记录为 25。关闭、图形页签、设置标题及窗口选项与发行版对应区域的横纵偏移均在两个截屏像素以内。七种语言的标题刷新、已选项重复点击和保存失败时保留原值由同一显示脚本的确定性用例覆盖。

原版和 Player 全图及上半屏的放大对照见 `assets_private/npr-room-ui/validation/graphics-2840/comparison.png`。回放报告 SHA-256 为 `7c156bae5110d546bd99707489dbf7388365fa1f6feefc9b4939ee0d8245562b`。

## 主线房间与工具存档

主线普通房间从齿轮进入图形页，窗口切换至 1600×900 并恢复 1280×720。退出设置后，笔记和待办均可编辑或读取，冷重开保留两页笔记和新增待办。[主线收据](evidence/2026-11-26/graphics-interface/main-room.json)记录原版参照、窗口截图、图形偏好及工具存档。


### 累计房间装配

在引擎目录运行 `python -m tools.npr_room.assemble_cumulative_room --manifest <清单> --output <新目录>`。清单用相对路径和 SHA-256 指定受管输入。输出包含正式房间、界面和窗景清单，以及记录源资源摘要、角色附件、灯组和事件数量的 `cumulative-room-receipt.json`。房间选择时段和天气时启用对应灯组，窗景由房间存档恢复。
