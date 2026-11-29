# 宿主与视图执行

编辑器、项目中心和 Player 在入口装配前端。窗口前端提供窗口、事件、输入焦点与显示缩放。Player 的 `--headless` 前端以设备图像作为输出，每个在途帧持有一张图像，以帧围栏管理下一次使用。离屏计时报告的显示模式为 `OFFSCREEN`。

`AzureHostView` 为两个宿主提供渲染图编译、串行与并行命令录制及通道计时。设备提交、围栏和命令池归宿主管理。`AzureHostValidation` 持有观察注册、验证脚本与本机传输，会话随宿主关闭。

## Player 回放

在已有项目上运行 `AzurePlayer --headless --project <项目文件> --capture-dir <输出目录> --capture-frames 4 --capture-fps 30` 可生成四帧离屏图像。`--width` 和 `--height` 设置输出尺寸。窗口默认读取所在显示器的界面缩放，离屏默认为 1。两条路径可用 `--game-ui-scale` 指定相同的缩放，合法范围为 0.25 至 4。

`AzurePlayer.HeadlessReplay` 使用庭院项目在相同分辨率和界面缩放下逐像素核对窗口与离屏输出，检查通道计时、界面绘制、动画推进及卸载计数。窗口焦点、编辑器播放及独立游戏包通过原有实窗回放覆盖。

## 图资源提交与释放

宿主在编译视图的渲染图后、录制命令前实现本次提交所需的虚拟资源。图形队列完成帧围栏后，资源池按提交序号回收租约。录制或提交失败时，宿主释放本次未提交的租约。重建交换链时，宿主等待设备空闲并清理已退休的分配。

`AzureHost.GraphResources` 调用生产视图录制入口，向设备缓冲区写入帧序号并回读。用例保留一个待提交的帧，放弃另一个帧，再通过围栏验证复用及销毁。

## 本地媒体服务

编辑器和 Player 在宿主装配时创建 `LocalMediaService`。宿主负责调用平台文件选择器和收集路径，项目逻辑通过 `IMediaLibraryService` 请求导入、查询进度或取消。项目运行时装配系统、脚本和玩法策略，独立于桌面文件选择器。
## 编辑器与播放器前端

`AzureRenderHost` 链接 `EditorFrontend`，负责场景编辑会话的绑定、拾取回调、界面初始化、文件拖放、自动操作和关闭确认。`AzurePlayerHost` 链接 `PlayerFrontend`，通过窗口或离屏宿主处理事件和退出。两者共用 `ApplicationFrontend` 接口和帧循环。Vulkan 设备选择、队列创建、交换链、命令池及时间戳查询池的实现位于 `src/app/AzureRenderDevice.cpp`。
