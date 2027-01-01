# UI Builder 界面编辑器

插件 `ui-editor` 由应用目录提供工厂，工程清单决定启停。
目标 `AzureUiEditor` 使用 `AzureEditor` 的面板、命令、文档服务和视口接口。
独立 Player 使用项目原有的 RML、RCSS 和运行绑定。
编辑工具与运行时均可单独使用。
初次构建使用默认目录。旧缓存可用 `cmake --preset msvc-release -UAZURE_EDITOR_PLUGINS` 刷新默认值。
自定义目录保留其他工厂，在列表中加入 `AzureUiEditor`。

## 所有权

编辑器主线程在安装时登记工厂和回调。每个场景标签拥有自己的界面文档。
文档以原文为准，元素和属性记录字节位置。外链样式表与 RML 共同构成保存单元。
编辑命令校验候选文档后发布快照。撤销和重做恢复快照，脏状态与上次保存的字节比较。
场景历史与界面历史按操作顺序回放。显式保存负责写入界面文件。
关闭标签页释放文档，切换工程时宿主先释放面板，再关闭插件。

## 工程选择

```json
{
  "plugins": [{"id": "ui-editor", "config": {"document": "assets:/hud.rml"}}]
}
```

省略 `config` 时，从 **Window > UI Toolkit > UI Builder** 新建或打开项目内的文档。
UI Builder 默认与 Scene 共用停靠区。UI Inspector 默认与 Inspector 共用右侧停靠区。
Palette 和 UI Inspector 在空状态下也提供创建和打开入口。
手动调整的停靠位置随工作区保存。
选择其他文档前先保存修改，或明确放弃修改。
写入前核对挂载路径和原始内容。磁盘有外部修改时保留编辑稿并报告冲突。

## 层级和组件

在空状态卡或 **••• > Create UI Document & Attach** 新建界面。
编辑器创建 `.rml` 和 `.azmeta`，并把资产标识写入 `azure.game-ui`。
单选物体且尚未绑定时，文档挂到该物体。其他情况创建名为 UI Document 的物体。
撤销挂载保留磁盘资产，保存场景后绑定持久化。

空状态的 **Open Existing…** 和 **••• > Open UI Document…** 可搜索工程内的 `.rml`。
通过 **Assets > Create > UI Document** 创建的文件位于当前项目目录。
双击文件打开。未绑定时，**Attach** 将文档挂到选中物体或新物体。
悬停在按钮上可核对挂载目标。

在 Inspector 的 UI Document 组件中单击 **Open in UI Builder** 可进入对应文档。
对于 `.azure2d`，编辑器打开它引用的 RML 覆盖层。
在同一场景中启用多个界面时，运行时按场景顺序读取首个启用的界面。

顶部绑定栏显示文档和绑定物体。单击物体定位场景节点，**Ping** 在 Project 中定位文件。
星号表示界面有待保存的修改。下方单行工具栏提供 **+ Element**、**Undo** 和 **Redo**。
面板变窄时，放不下的操作移到右侧 **•••** 菜单。
**Revert…** 经确认后放弃当前草稿并载入已保存的文件。

选择容器后用 **+ Element** 或右键菜单的 **Add Child Element** 插入元素。
右键单击树的空白区时，新元素插入文档根部。
在 **Palette** 中也可单击组件或将组件拖到树中的容器。

**•••** 菜单中的 **Move Up** 和 **Move Down** 调整同层顺序。
**Indent** 将元素移入上一容器，**Outdent** 将元素移出父容器。
**Duplicate** 复制子树并更新标识和树内的 `for` 引用，**Delete** 删除子树。
右键菜单也提供复制和删除操作。文档根节点保留。

**Save** 将文档和修改过的外链样式表写回原位。
关闭工程或场景标签前先保存界面。场景保存与界面保存各自独立。
外链 `href` 相对于 RML 文件，需位于同一项目挂载内。
单文件上限为 8 MiB，支持 64 个外链样式表和 256 层元素。

### 命令

| 操作 | 参数与结果 |
| --- | --- |
| `ui.create`、`ui.create-and-attach` | 前者传 `destination`，创建并索引文件。后者可传 `destination` 和目标 `node`，创建后打开并挂载 |
| `ui.attach` | 传 `asset`，可指定当前单选的 `node`，保留物体上已分配的文档 |
| `ui.open`、`ui.save` | 打开传 `document`、`asset` 或 `node` 之一。路径方式支持 `create` 新建草稿，`discard` 显式放弃当前修改。保存使用当前路径 |
| `ui.describe`、`ui.select` | 查询树、样式、选中项、资产、绑定物体、版本和脏状态。选择使用 `key` 或 `id` |
| `ui.insert`、`ui.move`、`ui.duplicate`、`ui.remove` | 插入使用 `kind`，复制和删除可传 `key`。目标容器用 `parent`，可用 `before` 指定插入位置 |
| `ui.patch` | 支持 `text`、`attributes`、`styles`。替换文本限纯文本叶节点 |
| `ui.rule` | 按 `href` 和 `selector` 编辑外链表中的最后一条同名顶层规则，传 `styles` |

树中的 `key` 仅对本次文档版本有效。写入时可传 `generation` 拒绝过期操作。
删除属性或样式声明时传空字符串。修改通过新的文档解析后才进入历史。
源文件支持注释、模板引用、布尔属性、内联样式和外链样式。
保留脚本和模板原文。视图只编辑当前源文件的元素。
RCSS 检查规则结构、声明、字符串和括号，具体属性值按 RmlUi 实际支持范围解释。

## 视口排版

在 **UI Inspector** 打开 **Preview**。设计画布按比例适配场景视口。
从工具栏的尺寸列表选择 **16:9**、**16:10** 或 **9:16**。
在视口点选元素，拖动选区移动，拖动四角或边中点改变尺寸。
已选容器覆盖子元素时，按住 `Ctrl` 点选子元素，也可从层级树选择。
场景操作轴挡住画布时，在视口工具栏点击“选择”即可隐藏操作轴。

**Snap** 以父级、画布和同级可见元素的边与中线为参考。
**••• > Show Guides** 显示吸附线、锚点和距定位容器四边的设计像素数。
按住 `Shift` 暂停吸附。`Esc` 或失焦取消拖动。
按住鼠标时仅更新预览，松开时整次拖动记入一条历史。

UI Inspector 左列显示字段名，右列显示编辑控件。
**Layout** 显示边框盒的画布坐标和宽高。拖动数值可微调。
**Anchor** 列表提供九个对齐位置，以及横向、纵向和双向拉伸。
定位操作写入绝对定位和边框盒尺寸。居中使用百分比与边距保存偏移。
`data-ui-anchor` 记录预设，Player 直接使用普通 RCSS 布局。

## 样式和绑定

在 **Content & Bindings** 修改文本、标识、类名及交互绑定。
单行字段按回车或移开焦点提交。文字框用 `Ctrl+Enter` 换行。
**Styles > Style Source** 默认写入当前元素。选择外链表后核对选择器，编辑共享规则。
清空单项声明可恢复继承值。新样式通过 RmlUi 属性解析器校验。

**Appearance** 提供背景色、文字颜色、透明度、边框和圆角。
**Typography** 提供字体、字号、行高、对齐和换行。
**Box Model** 接受带单位的表达式，也可按上、右、下、左拖动间距。
**Atlas & Nine-Slice** 可编辑图片路径、精灵名和裁切框。已指定的精灵优先。

图片裁切使用 `rect="x y width height"`。
九宫格先插入占位边框，再填写同一 `@spritesheet` 中的外框与内框名称。
设置边缘倍率或长度后按 **Apply Nine-Slice**，生成原生 `ninepatch` 装饰器。

| 接口 | 用途 |
| --- | --- |
| `ui.canvas` | 调整 `enabled`、`width`、`height`、`density`、`snap` 与 `guides` |
| `ui.measure` | 查询原生边框盒、定位容器、样式、可见性及超出范围 |
| `ui.anchor` | 传入 `name`，如 `top-left`、`center`、`bottom-right`、`stretch-x`、`stretch-y` 或 `stretch` |

### 预览范围

视口扩展从当前草稿创建临时 RmlUi 上下文，解析外链样式和项目资源。
画布缓存原生布局、三角形、字形和纹理，用编辑器绘制列表显示。
排版时间固定在起始帧。定位框按变换前的边框盒计算。
预览使用矩形裁剪。复杂蒙版、滤镜和游戏脚本效果以 Player 为准。

进入 Play、构建或剧情布局预览时，插件让出视口。
退出后重新排版。关闭 **Preview** 可以保留工具面板并操作场景。

## 绑定试看

在 **Palette > Preview Data** 输入挂载路径，点击 **Load JSON**。
在 **Language** 和 **Text Length** 列表切换语言和文本长度。
**Button State** 提供 **Normal**、**Hovered**、**Pressed** 和 **Disabled** 四种状态。
取消 **Simulate** 恢复原稿。**Unload** 释放当前数据表。

```json
{
  "schemaVersion": 1,
  "languages": {
    "en": {
      "normal": {"caption": "Continue?"},
      "long": {"caption": "Continue to the next checkpoint?"}
    },
    "zh": {
      "normal": {"caption": "继续吗？"},
      "long": {"caption": "是否继续前往下一个存档点？"}
    }
  }
}
```

`ui.mock` 接受 `file`、`enabled`、`language`、`length` 和 `state`。
`file` 使用项目挂载内的 JSON 路径，传空字符串可卸载。
每种语言需要 `normal`，`long` 可仅列出变化的键。
语言与状态只改变当前画布的临时 DOM。源文档、历史和 Player 均保留原始绑定。

文本键依次取 `data-bind`、`data-initial-text` 和 `id`。
输入控件预览其值。纯文本叶节点接收转义后的文本，容器保留子控件。
按钮和带 `data-action` 的控件使用 RmlUi 伪类匹配工程样式。
模拟状态用于外观检查，业务事件仍由运行时处理。

试看时画布标出溢出、裁剪及超出画布的元素。
点击 **Layout** 下的问题可定位控件，检查器可调节宽度、换行和字号。
滚动列表的可滚动内容也可能产生溢出提示。
`ui.measure` 返回 `overflowX`、`overflowY`、`clipped` 和 `outside` 供自动验收。

## 验证入口

Release 目标为 `AzureUiEditorTests`、`AzureRender`、`AzureEditorBare` 和 `AzurePlayer`。
通过仓库调度器执行 CTest 的 `AzureEditor.UiEditor` 和以下窗口用例。
每个用例使用单独的受管输出子目录，自动复制占位工程。

| 脚本 | `--case` | 参数 |
| --- | --- | --- |
| [窗口回放](../../../tests/ui_editor/test_window.py) | `builder`、`picker`、`compact`、`hierarchy`、`layout` | `--executable` 指向编辑器，`--output` 指向新目录 |
| [双端验收](../../../tests/ui_editor/test_acceptance.py) | `mock`、`switch`、`bare` | 与窗口回放相同，`bare` 使用空目录宿主 |
| [双端验收](../../../tests/ui_editor/test_acceptance.py) | `novel`、`hud` | 另传 `--player` 指向独立 Player |

窗口回放核对工具栏的高度和控件位置、菜单操作与属性列对齐。
每个用例把测量值和截图摘要写入 `result.json`。
`compact` 在 1100 × 720 的窗口中同时打开三种工具，核对同一物体上的组件和资产引用。
双端用例关闭编辑器后再启动 Player，在 1280 × 720、像素密度 1 下校验。
矩形四边按 RmlUi 的像素对齐规则分别取整，逐项核对 Player 截图中的实际边界。
完整项目入口见[三维 HUD](../../../tests/ui_editor/fixtures/hud/project.azureproject)和[二维对话](../../../tests/ui_editor/fixtures/novel/project.azureproject)。
