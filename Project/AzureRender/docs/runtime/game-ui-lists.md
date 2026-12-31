# 游戏界面列表与存档预览

适用于 Windows 的 RmlUi 文档。控件和帧数据归当前文档所有。
[GameUi](../../src/runtime/GameUi.hpp)在宿主线程更新。
脚本在文档挂载后调用下列接口。

## 重复列表

列表容器包含一个行模板。容器与子控件各自使用唯一标识。
容器使用块级或弹性布局。长列表设置高度和纵向滚动。

```xml
<div id="files"><button id="file" data-action="open">
  <azure-bitmap id="picture"></azure-bitmap><span id="label"></span>
</button></div>
```

```lua
self:ui_repeat("files", 2)
self:ui_text("label-1", "清晨")
self:ui_text("label-2", "傍晚")
```

`ui_repeat` 接受 0 至 512 行。重复时销毁旧行，保留最初的模板。
每行标识追加从 1 开始的序号。模板的动作名称保持不变。
将动作注册到工程输入表，纯鼠标动作可以绑定空键列表。

在 `self:pressed("open")` 成立时读取 `self:ui_row("files")`。
子控件命中沿父链定位行号。重新生成后行号归零。
控制器保存行号与业务键的对应关系。重排后重新生成映射。

## 预览读回

`self:ui_request_preview()` 请求一次 Player 输出读回。
同一文档只允许一个在途请求。未挂载或编辑器预览返回假。
菜单可等待 `self:ui_preview()` 从空串变为有效内容再显示。
等待期间由请求方冻结业务状态，设置超时并提供无图回退。

读回与正式截图共用[显示合成的捕获通道](../../src/render/features/screen_effects/ScreenComposition.cpp)。
宿主等待提交完成，按实际输出格式还原 RGBA。
独立预览不增加截图计数，也不写独立图片文件。
录制期间两方共用同一次读回。

[缩略图编码](../../src/runtime/UiSnapshot.hpp)按中心裁切到 16∶9。
每个输出像素采四点。固定输出 192 × 108 的 RGB 图像。
版本前缀为 `rgb1:`，整个字符串占 82949 字节。
随进度一起写入存档，包含缩略图的总量遵守单槽字节预算。

`self:ui_bitmap("picture-1", data)` 更新指定的 `azure-bitmap` 元素。
传入空串清空图片。格式错误返回假，保留原图。
模板须显式设置图片宽高。纹理随控件释放。
[界面测试](../../tests/GameUiTests.cpp)覆盖清空、重建和子控件命中。
[读回测试](../../src/app/tests/CaptureReplayTests.cpp)覆盖格式和截图计数。
