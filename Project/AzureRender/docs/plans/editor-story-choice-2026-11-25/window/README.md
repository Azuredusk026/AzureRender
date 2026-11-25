# 有截止条件的窗景制作验收

## 来源和可选状态

原版环境目录中，Brook 的剧情条件为 `special_nearspring2026_scenario_001`，截止时间为 2026 年 4 月 30 日 23 时 59 分 59 秒。
完整矩阵将 Brook 关联至环境声，窗景分支为空。本夹具用该条目索引截止规则，独立制作池塘和山丘两幅窗景。

夹具直接加载房间线的 `ambient-access.lua`。已取得剧情解锁的项目可用；未取得解锁的项目在截止时仍显示锁定，超过截止时间后隐藏。
山丘窗景始终可用。项目以自己的剧情条件、日期、图片和测试音运行。

## 截止配置编辑

修改项目脚本中池塘的截止时间，在编辑器刷新配置目录并重新导入该脚本资产，保存后重开。
从 Player 的窗景按钮打开选项，检查池塘的可见状态、锁定提示和山丘的选择结果。
子进程通过 `TZ` 指定本地时区。回放保存 Player 读取的本地时间，并与项目内的截止时间比较。

在引擎目录执行以下命令。`$editor` 为 Release 编辑器，`$player` 为媒体工作间 Player，
`$rule` 指向房间线的生产解锁脚本，`$output` 为受管任务内的新目录。

```powershell
python -B tools/test_editor_window_deadline.py --editor $editor --player $player --rule $rule --output $output
```

## 截止前后回放

批次 `2617` 运行四个独立 Player。截止时间延长五小时，在两个截止时间之间打开窗景列表时，编辑前的池塘已隐藏，重开后的池塘显示为锁定。点击锁定项显示剧情条件，音频启动数保持为零。

超过新截止时间后，无解锁记录的项目隐藏池塘，已有解锁记录的项目可以选择池塘。四次回放都能选择山丘。实际日期、时区、点击结果和播放计数见[截止收据](deadline.json)，画面与原始操作见[回放记录](deadline.zip)。

## 窗景背景与环境声

完整环境矩阵中的 DeepSea 同时具有窗景和环境声。此项用该条目索引声画配对，复用独立池塘与山丘项目。作者替换池塘的背景图片和循环测试音，在编辑器中重新导入这两个资产，保存并重开。两份资产各自保留原标识，山丘资源的内容摘要保持一致。

批次 `2623` 按池塘、山丘、池塘、池塘、山丘的次序点击。五次选择的窗景区域均与对应背景的 160 × 72 个像素完全一致。Player 依次解码池塘、山丘、池塘、山丘四份音频输入，累计启动数为 1、2、3、3、4。
[声画配对收据](media.json) · [原图、测试音、点击画面和解码日志](media.zip)

以截止配置回放生成的小剧场项目为输入，`$mediaOutput` 为新的受管输出目录。

```powershell
python -B tools/test_editor_window_media.py --editor $editor --player $player --project $project --output $mediaOutput
```

## 情人节甜点窗景

原版条目 `ValentineSweets` 读取 `ScenarioProgressData.PlayedScenarioGroupIDs`。其中含有 `special_valentine2026_scenario_002` 时解锁。未解锁时，本地时间严格超过 2026 年 2 月 28 日 23 时 59 分 59 秒才隐藏条目。原版以 `DateTime.Now` 比较完整时刻，房间脚本的时间输入精确到秒。

原版窗景编号为 22，场景对象 `_valentineSweets` 默认关闭。它包含十个糖果、甜甜圈、饼干和巧克力粒子渲染器。条目类型为单独窗景，环境声绑定为空。已解锁的玩家可以切换该对象，开关保存在 `EnviromentData.WindowViewDic` 对应项的 `IsActive` 字段。

独立项目用自制甜点图对应窗景。作者挂接脚本并保存场景，修改资源中的截止字段，再从编辑器刷新、重新导入、保存并重开。回放给每个测试档写入固定的本地时间输入，生产脚本读取该档的剧情进度，执行解锁判断并保存窗景开关。

```powershell
python -B tools/test_editor_valentine_window.py --editor $editor --player $player --rules $roomAssets --output $valentineOutput
```

批次 `2654` 完成五次 Player 回放。未解锁时，截止前一秒与截止瞬间均可看到锁定卡片，点击原位置后窗景保持关闭。后一秒卡片隐藏。已有指定剧情记录的档案仍可选中甜点，重开后恢复显示，再次点击可以关闭。屏幕指定区域与独立原图逐像素相符，五次回放的音频启动数均为零。
[原版字段与结果](valentine.json) · [编辑操作、截图与存档](valentine.zip)

主线批次 2666 完成编辑器重导入、保存与五次时间边界回放。批次 2670 从成品工程重新发布并核验包内文件，以全新测试档重复五种情况。截止前一秒与截止瞬间显示锁定，后一秒隐藏未持有项；已持有项可选择，重开保持选中，再次关闭可保存。全部画面使用制作项目的自制甜点图。[发布收据](main-valentine.json)和[回放画面](main-valentine-frames.zip)记录实际输入与存档。

## 摩天轮购买与换景

七项点数购买环境中，`FerrisWheel` 需要 1000 点，截止字段为 `0`。原版购买服务检查 `PointPurchaseDataV3.Point`，扣款后将环境名加入 `PurchasedEnvironments`。购买成功播放一次购买提示音，并触发窗景主按钮。摩天轮对应窗景编号 25，`_ferrisWheel` 对象含有蒙皮渲染器 `m_env_ferriswheel`，环境声绑定为空。

作者在独立项目中配置摩天轮、公园对照窗景和购买提示音，将草稿价格 1200 点改为 1000 点，在编辑器重新导入并保存。重开后，Player 读取同一资源。两处窗景各有独立的显示开关，购买记录和显示偏好分别写入 `room-purchases` 和 `room-windows`。

```powershell
python -B tools/test_editor_ferris_window.py --editor $editor --player $player --rules $roomAssets --output $ferrisOutput
```

批次 `2661` 完成四次 Player 回放。999 点时，界面显示余额不足，保留公园画面；1000 点时，确认购买后余额归零，摩天轮开启，购买音只播放一次。关闭公园并重开后恢复摩天轮。关闭摩天轮、开启公园并再次重开，公园画面恢复。在零余额下再次开启已购摩天轮，公园仍开启，购买账本逐字节一致。每次切换均按截图核对自制窗景的完整图像区域。
[原版来源与购买结果](ferris.json) · [编辑操作、截图、声音与存档](ferris.zip)

主线批次 2667 使用本地 Player 验证制作项目，批次 2671 从该工程重新发布，使用包内 Player 和新档复验。999 点保留公园且无购买记录，1,000 点确认后余额归零并播放一次购买提示音。四次启动的提示音计数为 0、1、0、0。切换公园、关闭摩天轮和再次重开后，账本始终只有一项。[主线收据](main-ferris.json)与[发布包画面](main-ferris-frames.zip)记录余额、两种窗景的显示状态和存档。

## 可玩房间的窗景入口

批次 2688 使用具备甜点解锁剧情记录和 1,000 点余额的存档，通过实际主树 Player 进入房间、打开环境声面板、前后翻页并截图。稳定后的关卡为 `assets:/room.azurelevel`。关卡的 344 个节点和项目内的界面、脚本、关卡引用均未检出这两项窗景的绑定。两种窗景的购买与开关覆盖见各自的独立制作项目。

Recovery 原场景的甜点窗景编号为 22，摩天轮为 25，已核对两个隔离参考帧与场景根绑定。甜点窗景在后续主树回放中接入实际房间。[甜点窗景的启用与重开](../../../acceptance/npr-room/evidence/2026-11-25/sweets-window/main-window.json)[房间状态、来源与释放收据](main-room-bindings.json)

[真实房间摩天轮](../../../acceptance/npr-room/evidence/2026-11-25/ferris-window/main-window.json)已完成余额边界、购买动画及重开回放。
