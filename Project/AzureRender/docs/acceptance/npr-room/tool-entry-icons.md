# 笔记与待办入口

## 房间操作

房间右侧的笔记本和勾选图标分别打开笔记、待办。鼠标经过时显示高亮图层，面板打开期间保持选中图标。再次点击同一入口会调用原有关闭和保存操作。教学指向笔记或待办时使用同一入口的位置。

## 参照及装配

Recovery Windows 1.17.3 的 `RoomScene/TopIcons` 下有 `IconNote_Button` 和 `IconTodo_Button`。两者的逻辑尺寸均为 88×88，普通和高亮状态分别组合圆形底图与功能图标。原图集保留透明边距，教学指示图为 100×100。三档横屏画面的图标尺寸按画面高度缩放。

以 `Evidence/UiResolutionManual` 的三张 Recovery 编辑器房间常态画面定位图标。1920×1080 时，笔记与待办的图标矩形左上角分别位于 (1805, 407) 和 (1805, 498)。比较区域位于图标中央，排除取决于房间背景的透明外圈。面板选中状态另外通过移开指针、点击编辑字段及截屏检查。

房间装配完成后运行以下命令，`$room` 为输入项目，`$candidate` 为新目录，`$inventory` 为 `source-lock/story-inventory.json`。

```powershell
python -B -m tools.npr_room.room_tool_icons --room $room --output $candidate --inventory $inventory
```

`room-tool-icons.rcss` 定义定位和指针状态。`room_tool_icons.py` 将图标及显隐调用接入已装配的 `assets/timer.rml`、`assets/notes.lua` 和 `assets/todo.lua`。`notes-toggle` 和 `todo-toggle` 保留原有动作。选中状态跟随面板实际打开或关闭的结果，编辑与存档契约由房间脚本持有。

`room-tool-icons-receipt.json` 登记输入文档、组合文档、两个控制器和七张图片的身份。复验使用 `tools/npr_room/test_room_tool_icons_player.py`，参数为 `--player`、`--resources`、`--room`、`--references` 与 `--output`。笔记和待办的面板内容、拖动及排序反馈按各自的操作路径验收。

## 截图对照

批次 2803 使用同一个共用 Release Player 和简体中文房间。下表为常态图标中央区域与 Recovery 的灰度相关系数。六处图标在横纵各两像素的搜索范围内，最佳位置均与原版重合。

| 画面尺寸 | 笔记 | 待办 |
| --- | ---: | ---: |
| 1280×720 | 0.9648 | 0.9158 |
| 1280×800 | 0.9920 | 0.9758 |
| 1920×1080 | 0.9938 | 0.9464 |

点击编辑字段后，两个入口与各自常态图标的平均灰度差在 37.265 至 41.670 之间。原版常态、Player 常态和 Player 面板打开截图保存在 `assets_private/npr-room-ui/validation/tool-entry-2803/`。其中 `comparison.png` 左半为笔记、右半为待办，每组依次为原版常态、Player 常态和 Player 打开状态。此项比较的取样范围为入口图标。

Windows 发行版的对照图为 `Evidence/OriginalGameCapture/original-day-room-1280.png`。运行分辨率为 1280×720，截屏含 150% 缩放的窗口边框。裁出 853×480 的客户区后，将同批 Player 截图缩至相同尺寸。笔记、待办的相关系数分别为 0.8084 和 0.8332，最佳位置分别相差 (0, 1) 与 (−1, 1) 个截图像素。复验时通过 `--retail` 指定该文件。

Recovery 独立程序的笔记、待办打开截图中，指针覆盖选中图标。Player 回放在点击编辑字段后取帧，指针已移开。按相同客户区抽取两组图标，笔记与待办中央区域的相关系数分别为 0.5086 和 0.4221。两幅局部并列图见同目录的 `active-comparison.png`。面板打开后的选中状态已通过输入回放，选中图标的逐像素复核仍需相同指针位置及光晕条件。

原版 `TooltipTarget` 为笔记和待办分别绑定 `ui_guide_note` 与 `ui_guide_todo`。鼠标停留后跟随指针的说明文字、退出延迟以及房间语言切换后的悬停效果待同位置回放。

批次 2811 的两个 Player 验证笔记编辑、多行输入、排序、删除、存档保护与重开。批次 2827 在同一组合房间验证待办的两次独立启动。每次进入房间先启动一条背景音乐，两轮待办操作分别触发五次和三次提示音。重开后保留任务文字及日期，最后一个列表和其中的任务仍可继续编辑。两个报告均归入入口截图目录。

## 主线房间

主线在同一版房间复验三档笔记与待办入口、打开状态和关闭返回，核对教学与首章底纹。三个窗口的六处对照、原版客户区、手动推进及预览退出均记录于[主线实景收据](evidence/2026-11-26/tool-entry-icons/main-room.json)。
