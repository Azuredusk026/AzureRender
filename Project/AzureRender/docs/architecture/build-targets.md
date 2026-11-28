# 构建目标与资源格式

`AzureRhi` 编译设备命令、图像视图和分配器。`AzureGraph` 编译渲染图和瞬态资源池。两个对象库都纳入 `AzureRenderCore`。编辑器和 Player 通过各自的宿主目标链接共享视图及验证服务。

资源格式测试由 `cmake/AzureAssetFormatTests.cmake` 注册。`BUILD_TESTING` 开启时，CTest 提供格式注册、模型、图像、纹理容器和编辑器纹理导出五项检查。编辑器检查通过真实界面导出 DDS 与 KTX2，并使用含中文和表情符号的目录。

`AzureStbImageWriter` 编译第三方 PNG 写入器。Windows 的 MSVC Debug 构建对这个对象启用优化，维持逐帧截图和交互回放的时间预算。调用者及资产加载器使用各自构建配置的调试选项。
