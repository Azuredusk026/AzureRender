# 体积云介质

`AzureVolumetricClouds` 提供密度场与光学传输。密度场采用三维规则格点，X 索引连续。各轴格点端点对应归一化坐标 0 和 1。密度为 0 至 1 的无量纲值，消光系数单位为每米。

射线方向在积分前归一化。可见区间由云体边界、相机位置和不透明表面的米制距离共同决定。正无穷距离表示天空。积分使用中点密度和 Beer–Lambert 透射，步预算分配到整个可见区间。输出包含线性 RGB 散射辐亮度和标量透射率。

## 视口资源

`VolumetricCloudsFeature` 持有两张低分辨率追踪纹理。
每个在途帧分别绑定追踪和重建的输入输出。
渲染图负责追踪写入与重建采样之间的同步。
视口尺寸变化或功能卸载时，功能释放追踪纹理并使历史失效。

每个在途槽位分别持有阴影参数和积分参数缓冲区。
计算预处理阶段写入阴影参数。
不透明场景阶段取得大气光照后写入积分参数。
追踪、重建和时域融合共享这份积分参数。
功能挂载时，宿主为每个槽位绑定阴影、追踪、重建和时域融合的参数缓冲区。
每个缓冲区在同一帧内只写入并刷新一次。

视图允许同时提交 `N` 帧时，历史环容纳 `N + 1` 对纹理。
每对纹理记录半分辨率的云层辐亮度和距离。
最早的在途帧仍会读取前一帧的纹理。
提交成功后，当前纹理成为下一帧的历史输入。
放弃帧时保留上次提交的位置。
调整视口尺寸时，宿主先等候在途工作完成。

重建条件与海面反射见[双分辨率追踪与重建](../../../../docs/architecture/environment-features.md#双分辨率追踪与重建)。
默认六段光照的采样位置和权重见[太阳光深积分](../../../../docs/architecture/environment-features.md#太阳光深积分)。
双景画质、透射率和整帧计时见[高斯拉道求积复验](../../../../docs/architecture/environment-features.md#高斯拉道求积复验)。
竖直方向的[天光光深积分](../../../../docs/architecture/environment-features.md#天光光深积分)复用视线密度并在上方补采一次。

## 构建

集成端以 `add_subdirectory(src/render/features/volumetric_clouds)` 注册目标，使用 `AzureRender::VolumetricClouds` 链接。模块也可独立配置。

```powershell
cmake -S src/render/features/volumetric_clouds -B build/cloud-medium
cmake --build build/cloud-medium --config Release
ctest --test-dir build/cloud-medium -C Release --output-on-failure
```
