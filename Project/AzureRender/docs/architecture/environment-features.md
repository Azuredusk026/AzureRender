# 海天功能与数值参照

大气、海洋和体积云位于 `src/render/features/` 的三个独立目录。大气通过 `AzureRender.AtmosphereTransmittance` 检查球壳中的光程与透射。海洋通过 `AzureEngine.OceanSpectrum` 对照频谱和直接逆离散傅里叶变换。体积云通过 `AzureRender.CloudMedium` 检查密度采样、米制消光和遮挡距离。

大气参数标识为 `azure.atmosphere`。第一版参数定义见 `src/scene/EnvironmentComponents.hpp`，文档样例为 `tests/fixtures/environment-atmosphere-v1.json`。

## 管线装配

关卡在 `renderSettings` 中保存 `pipelineId` 和 `featureIds`。例如 `{"pipelineId":"character","featureIds":["sample.shadow-clear"]}` 选择角色渲染器并注册阴影清除阶段。`.azscene` 在 `sceneRenderer` 后用 `renderPipeline` 行保存同一对象。已有文档沿用场景类型与网格资源选择渲染器。功能列表覆盖管线默认值，空列表表示只运行基础渲染器。

每个视图独立装配功能。执行顺序为计算预处理、阴影、天空大气、不透明场景、水面、体积、透明、后处理。基础场景渲染器在不透明阶段声明自身的图节点。同一阶段按注册表的依赖顺序声明功能。

## 环境组件

`azure.atmosphere`、`azure.ocean-surface` 和 `azure.volumetric-cloud` 使用版本 1 的组件信封。关卡通过实体组件保存参数。属性名、单位、数值范围和默认值可通过组件注册表查询。行星半径、云层高度和海浪高度以米计，风速以米每秒计，主光方向使用世界坐标单位向量。

编辑器环境面板按注册表列出管线和可选功能。选中带环境组件的关卡实体后，面板根据反射属性显示编辑控件。连续拖动使用同一编辑事务，撤销和重做作用于完整修改。
## 大气与海面

`environment.atmosphere` 在光学参数变化时计算透射率与多重散射查找表，每帧更新天空视图与空气透视。几何表面使用场景深度确定空气透视的采样距离。黑板键 `atmosphereLighting` 提供四张查找表、太阳方向和辐照度。

`environment.fft-ocean` 按实体上的风速、风向、浪高、随机种子和尺度生成三至四层 Phillips 频谱。两个方向的 Stockham 逆变换产生位移纹理数组，法线与泡沫计算使用相邻位移。水面投影网格参与场景深度测试并写入深度。独立工程入口为 `projects/OceanClouds/project.azureproject`。

`AzureRender.AtmosphereGpu` 将设备透射率与 CPU 光程积分逐点比较。`AzureRender.FftOceanGpu` 读回三层位移，逐纹素比较三个坐标分量与 CPU 直接逆变换结果。

## 球壳体积云

`environment.volumetric-clouds` 生成两张可平铺的三维噪声纹理。每帧先计算地面云影，再以半分辨率沿视线积分云层。光照积分使用太阳方向、天空查找表、粉末效应和多重散射近似。历史帧依据世界坐标及风场位移重投影，深度和光学条件决定历史样本是否有效。合成阶段使用不透明场景及水面深度做双边上采样。

云影覆盖相机附近 8 千米见方的地面，纹理坐标按阴影纹素对齐。海面与不透明物体读取同一张云影图。`AzureRender.CloudTransportGpu` 读回设备生成的形状噪声、细节噪声与云影，在 CPU 上沿同一批垂直光线重建密度，并用 `CloudMedium` 独立积分透射率。

## 本机工程标定

参考工程 Wave 的五个计算阶段分别处理初始谱、旋转因子、相位演化、蝶形变换和波面合成。AzureRender 使用米、秒和弧度描述频谱，重力加速度为 9.81 m/s²。傅里叶系数按自然序存放，零频位于索引零，Stockham 逆变换按二维网格总点数归一化。

Seaside 工程的 `SkyandFogSettingsProfile.asset` 提供了云底 1200 米、厚度 7000 米、64 个视线采样和 6 个光照采样的标定依据。球壳求交使用局部切平面坐标，形状噪声与细节侵蚀由本工程的 GLSL 生成。散射色调为线性 RGB (0.74, 0.93, 1.0)，密度倍率为 0.588。属性面板可调整曲率、光照步数、密度、高度扭曲和云影范围。

`Seaside.unity` 中的海水吸收距离为 3.6 米，泡沫持续倍率为 0.5。`Post.asset` 使用固定曝光 12.8 EV；该曝光属于 HDRP 光度标定，AzureRender 通过自身的辐照度和色调映射控制亮度。本工程的 C++、GLSL 与程序化纹理由本仓库实现。
