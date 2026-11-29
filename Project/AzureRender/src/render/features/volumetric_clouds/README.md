# 体积云介质

`AzureVolumetricClouds` 提供密度场与光学传输。密度场采用三维规则格点，X 索引连续。各轴格点端点对应归一化坐标 0 和 1。密度为 0 至 1 的无量纲值，消光系数单位为每米。

射线方向在积分前归一化。可见区间由云体边界、相机位置和不透明表面的米制距离共同决定。正无穷距离表示天空。积分使用中点密度和 Beer–Lambert 透射，步预算分配到整个可见区间。输出包含线性 RGB 散射辐亮度和标量透射率。

## 构建

集成端以 `add_subdirectory(src/render/features/volumetric_clouds)` 注册目标，使用 `AzureRender::VolumetricClouds` 链接。模块也可独立配置。

```powershell
cmake -S src/render/features/volumetric_clouds -B build/cloud-medium
cmake --build build/cloud-medium --config Release
ctest --test-dir build/cloud-medium -C Release --output-on-failure
```
