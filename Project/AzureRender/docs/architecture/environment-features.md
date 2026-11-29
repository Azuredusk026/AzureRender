# 海天功能与数值参照

大气、海洋和体积云位于 `src/render/features/` 的三个独立目录。大气通过 `AzureRender.AtmosphereTransmittance` 检查球壳中的光程与透射。海洋通过 `AzureEngine.OceanSpectrum` 对照频谱和直接逆离散傅里叶变换。体积云通过 `AzureRender.CloudMedium` 检查密度采样、米制消光和遮挡距离。

大气参数标识为 `azure.atmosphere`。第一版参数定义见 `src/runtime/EnvironmentComponents.hpp`，文档样例为 `tests/fixtures/environment-atmosphere-v1.json`。
