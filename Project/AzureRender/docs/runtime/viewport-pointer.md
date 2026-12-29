# 视口指针

`viewport-pointer` 向指定节点注册 `viewport` 服务。项目可用它实现视口画笔、拖动旋转或滚轮缩放。工程需要装配游戏界面，空白区可留给场景操作。

在 `project.azureproject` 的 `runtime.systems` 数组中加入以下条目。把 `camera` 换成接收输入的节点标识。

```json
{"id": "viewport-pointer", "config": {"node": "camera"}}
```

在同一节点的 Lua 脚本中读取当前样本。

```lua
local pointer = self:service("viewport", "pointer", {})
local pressure = pointer.valid and pointer.down and 1 or 0
target:set("azure.mesh-strands", "brush", {pointer.x, pointer.y, pressure})
```

`target` 为脚本已取得的网格节点。画笔需要持续更新，抬起或失去输入时把压力设为 0。

| 字段 | 含义 |
| --- | --- |
| `valid` | 游戏拥有焦点，指针位于视口内且归场景使用 |
| `down` | 有效样本中的鼠标左键按下状态 |
| `x`、`y` | 左上角为原点，向右和向下增大，范围为左闭右开的单位区间 |
| `aspect` | 有效采样时渲染区域宽度与高度之比 |
| `wheel` | 场景收到的竖直滚轮累计量，向上为正。每次保存读数，使用相邻差值 |

命中按钮、输入控件或带有动作的祖先元素时，界面拥有指针。从控件开始的拖动在松开前始终归界面。视口改变尺寸时清除有效标记，下一次采样使用新尺寸。固定步之间共用采样，读取服务不会消耗滚轮。

[界面采样](../../src/runtime/GameUi.cpp)负责坐标归一化与控件判定。[节点服务](../../src/gameplay/ViewportPointerSystem.cpp)只读取当前上下文，场景切换和关闭时注销自己的服务。[输入回归](../../tests/GameUiTests.cpp)覆盖控件点击、拖离、归一化及视口外松开。
