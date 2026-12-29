# 互动叙事工程

## 操作

鼠标点 **Next** 或按空格前进。点 **Save** 或按 S 保存，点 **Load** 或按 L 读档。
各场景使用当前项目的存档目录。二维和三维舞台共用一份进度。

## 项目指令

在编辑器中打开 `stage.azurelevel`，选择 **Story Writing** 的首句。
通过 **+ Command** 插入 **Give item**，把 **Item** 设为 **key**，点 **Apply**。
在物品节点后插入 **Mini game**，把 **Leave** 指向自身的 **Retry** 入口。
在首句的时间轴加入 **Stat change** 键。回到首句，点 **Play story**。

等数值变化后点 **Next**，查看钥匙数量。
点 **Hit** 增加进度。点 **Leave** 返回重试入口。
再次点两次 **Hit** 完成小游戏，查看分数。

## 其他场景

用编辑器资源浏览器打开以下场景。独立运行时由工程清单的 `startupScene` 指定入口。

| 场景 | 操作 |
|---|---|
| `flat.azurelevel` | 前进到近景，观察矩形位置和大小 |
| `space.azurelevel` | 在同一段剧情检查三维方块动作和相机 |
| `shop.azurelevel` | 进入商店后点 **Select**，保存，再用 **Signal** 插入剧情，点 **Next** 返回，点 **Buy** 付款 |
| `legacy.azurelevel` | 在首句保存，前进一句后读档，检查原版剧本的变量恢复 |
