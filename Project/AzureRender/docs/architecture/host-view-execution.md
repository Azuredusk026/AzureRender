# 宿主与视图执行

编辑器、项目中心和 Player 在入口装配前端。窗口前端提供窗口、事件、输入焦点与显示缩放。Player 的 `--headless` 前端以设备图像作为输出，每个在途帧持有一张图像，以帧围栏管理下一次使用。离屏计时报告的显示模式为 `OFFSCREEN`。

`AzureHostView` 为两个宿主提供渲染图编译、串行与并行命令录制及通道计时。设备提交、围栏和命令池归宿主管理。`AzureHostValidation` 持有观察注册、验证脚本与本机传输，会话随宿主关闭。

## Player 回放

在已有项目上运行 `AzurePlayer --headless --project <项目文件> --capture-dir <输出目录> --capture-frames 4 --capture-fps 30` 可生成四帧离屏图像。`--width` 和 `--height` 设置输出尺寸。窗口默认读取所在显示器的界面缩放，离屏默认为 1。两条路径可用 `--game-ui-scale` 指定相同的缩放，合法范围为 0.25 至 4。

`AzurePlayer.HeadlessReplay` 使用庭院项目在相同分辨率和界面缩放下逐像素核对窗口与离屏输出，检查通道计时、界面绘制、动画推进及卸载计数。窗口焦点、编辑器播放及独立游戏包通过原有实窗回放覆盖。
