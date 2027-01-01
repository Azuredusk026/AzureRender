# Azure Studio 控件与窗口回归

## 控件使用

界面颜色由 [ThemeTokens.hpp](../ThemeTokens.hpp) 定义，控件高度和间距由 [UiMetrics.hpp](../UiMetrics.hpp) 统一缩放。编辑器在 [EditorTheme.cpp](../../editor/EditorTheme.cpp) 中设置 ImGui 样式。插件通过 [Widgets.hpp](../Widgets.hpp) 使用公共控件。

| 控件 | 调用约定 |
| --- | --- |
| `beginToolbarStrip` 和 `endToolbarStrip` | 默认高度为 28 个逻辑像素，显式高度使用屏幕像素。每次开始后都要结束。返回 `false` 时跳过内部绘制。 |
| `toolbarSeparator` | 在前一个控件右侧画竖线，下一项直接跟随。普通相邻按钮之间调用 `ImGui::SameLine()`。 |
| `segmentedControl` | 调用方持有从零开始的选中索引。选择发生改变时返回 `true`。重复标签按索引区分。 |
| `toolbarOverflowMenu` | 同一窗口中的各菜单使用独立 ID。弹出后调用回调，菜单项使用 `ImGui::MenuItem`。 |
| `assetBindingBar` | 绑定对象可选，点击对象调用选择回调。所属面板处理 Ping 与 Save，Save 保持为最后一项以供输入回放记录。 |
| `emptyStateCard` | 占用剩余内容区。省略次操作时显示单按钮，空间不足时主次操作上下排列。 |

工具栏按钮使用 `ButtonVariant::Toolbar`。常态背景透明，选中时传入 `selected`。主操作使用 `Primary`，破坏性操作使用 `Danger`。禁用时提供原因提示。

同一面板里的工具栏、分段组和菜单分别使用稳定的 ID。模式索引由面板持有，菜单回调只在弹出时绘制。下面的工具栏把常用操作放在左侧，把定位命令放入溢出菜单。

```cpp
if (ui::beginToolbarStrip("tools")) {
    if (ui::button("Save", {ui::ButtonVariant::Toolbar})) save();
    ui::toolbarSeparator();
    if (ui::segmentedControl("mode", {"Design", "Preview"}, mode))
        setPreview(mode == 1);
    ImGui::SameLine();
    ui::toolbarOverflowMenu("more", [&] {
        if (ImGui::MenuItem("Frame All")) frameAll();
    });
}
ui::endToolbarStrip();
```

在 100% 缩放下，主窗口菜单、工具栏和状态栏分别高 24、32 和 22 px。面板内的绑定条高 26 px。

绘制文字时使用 `text`、`muted` 或 `primaryText`，主操作的底色使用 `accent`。列表与树的选中行使用 `selected` 和 `selectedHover`。ImGui 的原生列表和折叠头共用 `ImGuiCol_Header`，需要单独设置选中行颜色的面板可通过 [`ui::ScopedStyle`](../UiScopes.hpp) 限定颜色作用域。

## 验收范围

- [NodeGraphWidgetTests.cpp](NodeGraphWidgetTests.cpp) 在独立 ImGui 上下文中检查绘制顶点、裁剪、缩放、鼠标命中、选择回调和弹出菜单。CTest 名为 `AzureUi.NodeGraphWidgets`。
- [UiFoundationTests.cpp](../../../tests/UiFoundationTests.cpp) 验证主题、帧尺寸、DPI 变化和样式恢复。[EditorWorkspaceTests.cpp](../../../tests/EditorWorkspaceTests.cpp) 验证停靠锚点与空间预算。对应 CTest 为 `AzureEditor.UiFoundation` 和 `AzureEditor.Workspace`。
- [test_studio_gui.py](../../../tests/python/test_studio_gui.py) 的 `--only menus` 检查默认窗口几何与截图颜色。`--only docks` 检查激活页签顶线、停靠区域、拖动分隔条、手动换位、重启恢复和布局重置。省略 `--only` 时还会运行播放、快捷键和插件切换检查。
- [test_studio_controls.py](../../../tests/python/test_studio_controls.py) 配合 `--executable` 和 `--output` 验证菜单、剪贴板、资源行和缩略图交互。窗口回放使用独立项目副本与配置目录。
- [test_window.py](../../../tests/ui_editor/test_window.py) 和 [test_acceptance.py](../../../tests/ui_editor/test_acceptance.py) 验证 UI Builder 在预览和保存之间切换。[animator_material_graph_window.py](../../../tests/plugins/animator_material_graph_window.py) 验证绑定对象选择。[audio_window.py](../../../tests/plugins/audio_window.py) 验证 Ping 定位后暂停试听以及返回混音区后恢复播放。

Story Graph、Animator、Shader Graph 和 UI Builder 默认与 Scene 同区。UI Builder 保留注册 ID `ui-hierarchy`，在 Scene 页签操作画布，在 UI Builder 页签保存文档。Audio Mixer 和 Animation 与 Project、Console 共用底部停靠区。初始布局会随活动工具调整底栏高度，手动拖动后保留用户设置。
