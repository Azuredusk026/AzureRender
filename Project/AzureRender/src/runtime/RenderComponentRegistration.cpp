#include "runtime/RenderComponentRegistration.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/EnvironmentComponents.hpp"
#include "runtime/SunOrientation.hpp"
#include "runtime/ScreenBlur.hpp"
#include "runtime/ScreenSignal.hpp"
#include "scene/MaterialEmission.hpp"
#include "scene/MeshStrands.hpp"
#include "scene/GranularSurface.hpp"
#include "scene/ShorelineComponent.hpp"
#include "scene/SkyLayer.hpp"
#include "scene/ParticleEmitter.hpp"
#include "scene/WaterMediumComponent.hpp"
#include "ecs/LightControl.hpp"
#include "ecs/LightingSelector.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "scene/IndirectLightComponents.hpp"
#include "scene/PlanarReflector.hpp"

namespace azurerender {
namespace {
template <class Member>
auto field(const char* name, const char* label, Member member, double low, double high, const char* unit = "",
           unsigned precision = 3) {
    return reflection::withEditor(reflection::property(name, label, member, low, high), unit, precision, true);
}

void registerEnvironmentComponents(ComponentRegistry& registry) {
    using Sky = scene::SkyLayer;
    registry.registerRenderComponent<Sky>(reflection::reflectedType<Sky>(
        Sky::kTypeId, Sky::kVersion,
        {field("enabled", "启用", &Sky::enabled, 0, 1, "", 0),
         field("cloudCoverage", "云量", &Sky::cloudCoverage, 0, 1),
         field("cloudBankHeight", "地平线云带高度", &Sky::cloudBankHeight, 0, 1),
         field("cloudBankVariation", "云带起伏", &Sky::cloudBankVariation, 0, 1),
         field("cloudBankOpacity", "云带不透明度", &Sky::cloudBankOpacity, 0, 1),
         field("starIntensity", "星光强度", &Sky::starIntensity, 0, 8),
         field("horizon", "地平线仰角正弦", &Sky::horizon, -.75, .75),
         field("cloudDepth", "多层云量", &Sky::cloudDepth, 0, 1),
         field("cloudSoftness", "云缘柔度", &Sky::cloudSoftness, .25, 6),
         field("starClustering", "星群聚集度", &Sky::starClustering, 0, 1),
         field("starDensity", "星点密度", &Sky::starDensity, 0, 3),
         field("backgroundScale", "可见天空亮度倍率", &Sky::backgroundScale, 0, 16),
         field("gradientMix", "天空渐变混合", &Sky::gradientMix, 0, 1),
         field("zenithColor", "天顶颜色", &Sky::zenithColor, 0, 8),
         field("horizonColor", "地平线颜色", &Sky::horizonColor, 0, 8),
         field("cloudLighting", "云层受光混合", &Sky::cloudLighting, 0, 1),
         field("cloudColor", "云体颜色", &Sky::cloudColor, 0, 64),
         field("cloudHighlightColor", "向光云缘颜色", &Sky::cloudHighlightColor, 0, 64),
         field("highAltitudeCloudColor", "高层云颜色", &Sky::highAltitudeCloudColor, 0, 64),
         field("hazeColor", "地平线薄雾颜色", &Sky::hazeColor, 0, 64),
         field("cloudLightDirection", "云层入射光方向", &Sky::cloudLightDirection, -1, 1),
         field("cloudSunHighlightFalloff", "向光云缘衰减指数", &Sky::cloudSunHighlightFalloff, .1, 256),
         field("aurora", "极光强度", &Sky::aurora, 0, 4),
         field("cityLights", "城市灯光", &Sky::cityLights, 0, 4),
         field("particleKind", "粒子类型", &Sky::particleKind, 0, 6, "", 0),
         field("particleDensity", "粒子密度", &Sky::particleDensity, 0, 1),
         field("particleSize", "粒子尺寸", &Sky::particleSize, .25, 3),
         field("particleSpeed", "天气动画速率", &Sky::particleSpeed, 0, 4),
         field("wind", "横向风速", &Sky::wind, -2, 2),
         field("particleTint", "粒子颜色增益", &Sky::particleTint, 0, 4),
         field("seed", "天气种子", &Sky::seed, 0, 4095, "", 0)}));
    registry.setPresentation(Sky::kTypeId, {"Procedural Sky", "环境渲染"});
    registry.registerRenderComponent<SunOrientation>(reflection::reflectedType<SunOrientation>(
        SunOrientation::kTypeId, 1,
        {field("enabled", "启用节点太阳朝向", &SunOrientation::enabled, 0, 1, "", 0)}));
    registry.setPresentation(SunOrientation::kTypeId, {"Sun Orientation", "环境渲染"});
    using LightControl = ecs::LightControlComponent;
    registry.registerComponent<LightControl>(reflection::reflectedType<LightControl>(
        LightControl::kTypeId, 1, {field("enabled", "启用", &LightControl::enabled, 0, 1, "", 0)}));
    registry.setPresentation(LightControl::kTypeId, {"Light Control", "Rendering"});
    using Selector = ecs::LightingSelector;
    registry.registerComponent<Selector>(reflection::reflectedType<Selector>(
        Selector::kTypeId, 1, {field("index", "时段索引", &Selector::index, 0, Selector::kMaxEntries - 1, "", 0)}));
    registry.setPresentation(Selector::kTypeId, {"Lighting Selector", "环境渲染"});
    registry.registerComponent<ScreenBlur>(reflection::reflectedType<ScreenBlur>(
        ScreenBlur::kTypeId, 1,
        {field("radius", "场景模糊半径", &ScreenBlur::radius, 0, 12, "px"),
         field("weight", "混合权重", &ScreenBlur::weight, 0, 1)}));
    registry.setPresentation(ScreenBlur::kTypeId, {"Screen Blur", "Effects/Screen Effects"});
    using Signal = ScreenSignal;
    const auto texture = [](const char* name, const char* label, std::string Signal::* member) {
        return reflection::withReference(field(name, label, member, 0, 0), "asset", {"texture"});
    };
    registry.registerComponent<Signal>(reflection::reflectedType<Signal>(
        Signal::kTypeId, 1,
        {field("ratio", "覆盖率", &Signal::ratio, 0, 1),
         field("unstable", "时间线调制", &Signal::unstable, 0, 1),
         field("length", "横向比例", &Signal::length, -1, 1),
         field("dotScale", "纵向格数", &Signal::dotScale, 1, 128),
         field("speed", "更新频率", &Signal::speed, 0, 128, "Hz"),
         field("color", "主色", &Signal::color, 0, 8),
         field("color2", "副色", &Signal::color2, 0, 8),
         texture("ramp", "主色带", &Signal::ramp),
         texture("ramp2", "副色带", &Signal::ramp2),
         texture("flow", "位移纹理", &Signal::flow),
         texture("timeline", "时间线", &Signal::timeline)}));
    registry.setPresentation(Signal::kTypeId, {"Signal Interference", "Effects/Screen Effects"});
    registry.addValidation(Signal::kTypeId, [](const Json& data) {
        if (data.at("ratio").get<float>() > 0.F)
            for (const char* field : {"ramp", "ramp2", "flow", "timeline"})
                if (data.at(field).get_ref<const std::string&>().empty())
                    throw std::invalid_argument("Active screen signal requires all four maps");
    });
    using Emission = scene::MaterialEmission;
    registry.registerRenderComponent<Emission>(reflection::reflectedType<Emission>(
        Emission::kTypeId, 1,
        {field("slot", "材质槽", &Emission::slot, 0, 0),
         field("targetNode", "目标节点", &Emission::targetNode, 0, 0),
         field("gain", "发光倍率", &Emission::gain, 0, Emission::kMaxGain),
         field("playColorTrack", "播放发光颜色", &Emission::playColorTrack, 0, 1),
         field("trackStartSeconds", "颜色动画起点", &Emission::trackStartSeconds, 0,
               (std::numeric_limits<float>::max)(), "s")}));
    registry.setPresentation(Emission::kTypeId, {"Material Emission", "Rendering"});
    registry.addValidation(Emission::kTypeId, [](const Json& data) {
        if (data.at("slot").get_ref<const std::string&>().size() > 256 ||
            data.at("targetNode").get_ref<const std::string&>().size() > 256)
            throw std::invalid_argument("Material emission slot or node id too long");
    });
    {
        using PostProcess = ecs::PostProcessVolumeComponent;
        constexpr float maxDistance = (std::numeric_limits<float>::max)();
        constexpr float minExtent = std::numeric_limits<float>::denorm_min();
        registry.registerComponent<PostProcess>(reflection::reflectedType<PostProcess>(
            PostProcess::kTypeId, PostProcess::kVersion,
            {field("enabled", "启用", &PostProcess::enabled, 0, 1, "", 0),
             field("priority", "优先级", &PostProcess::priority, -1000, 1000, "", 0),
             field("layer", "体积层", &PostProcess::layer, 0, 31, "", 0),
             field("weight", "混合权重", &PostProcess::weight, 0, 1),
             field("channelMask", "Override Channels", &PostProcess::channelMask, -1, PostProcess::kAllChannels, "", 0),
             field("toneMode", "Tone (0 Off, 1 Neutral, 2 ACES)", &PostProcess::toneMode, 0, 2, "", 0),
             field("fringeGreen", "Green Dispersion", &PostProcess::fringeGreen, -.05, .05, "", 4),
             field("fringeBlue", "Blue Dispersion", &PostProcess::fringeBlue, -.05, .05, "", 4),
             field("shape", "Shape (0 Global, 1 Box, 2 Sphere)", &PostProcess::shape, 0, 2, "", 0),
             field("center", "World Center", &PostProcess::center, -maxDistance, maxDistance, "m"),
             field("halfExtents", "Box Half Extents", &PostProcess::halfExtents, minExtent, maxDistance, "m"),
             field("radius", "Sphere Radius", &PostProcess::radius, minExtent, maxDistance, "m"),
             field("blendDistance", "Blend Distance", &PostProcess::blendDistance, 0, maxDistance, "m"),
             field("startSeconds", "开始时间", &PostProcess::startSeconds, 0, 604800, "s"),
             field("durationSeconds", "持续时间", &PostProcess::durationSeconds, 0, 604800, "s"),
             field("fadeInSeconds", "淡入时间", &PostProcess::fadeInSeconds, 0, 604800, "s"),
             field("fadeOutSeconds", "淡出时间", &PostProcess::fadeOutSeconds, 0, 604800, "s"),
             field("periodSeconds", "重复周期", &PostProcess::periodSeconds, 0, 604800, "s"),
             field("overrideWhiteBalance", "覆盖白平衡", &PostProcess::overrideWhiteBalance, 0, 1, "", 0),
             field("whiteBalanceTemperature", "色温偏移", &PostProcess::whiteBalanceTemperature, -100, 100),
             field("whiteBalanceTint", "色调偏移", &PostProcess::whiteBalanceTint, -100, 100),
             field("overrideLutContribution", "覆盖查找表权重", &PostProcess::overrideLutContribution, 0, 1, "", 0),
             field("lutContribution", "查找表权重", &PostProcess::lutContribution, 0, 1),
             field("overrideBloomShape", "覆盖泛光形状", &PostProcess::overrideBloomShape, 0, 1, "", 0),
             field("bloomSoftKnee", "泛光软膝", &PostProcess::bloomSoftKnee, 0, 1),
             field("bloomScatter", "泛光散射", &PostProcess::bloomScatter, 0, 1),
             field("exposureEv", "曝光偏移", &PostProcess::exposureEv, -8, 8, "EV", 3),
             field("saturation", "饱和度", &PostProcess::saturation, 0, 2, "", 3),
             field("vibrance", "自适应饱和度", &PostProcess::vibrance, -2, 3, "", 3),
             field("contrast", "对比度", &PostProcess::contrast, 0, 2, "", 3),
             field("tint", "色调增益", &PostProcess::tint, 0, 2, "", 3),
             field("lift", "暗部抬升", &PostProcess::lift, -1, 1, "", 3),
             field("gamma", "中间调伽马", &PostProcess::gamma, 0.2, 4, "", 3),
             field("bloomEnabled", "启用泛光", &PostProcess::bloomEnabled, 0, 1, "", 0),
             field("bloomThreshold", "泛光阈值", &PostProcess::bloomThreshold, 0, 8, "", 3),
             field("bloomStrength", "泛光强度", &PostProcess::bloomStrength, 0, 2, "", 3),
             field("vignetteStrength", "暗角强度", &PostProcess::vignetteStrength, 0, 1, "", 3),
             field("vignetteInner", "暗角内径", &PostProcess::vignetteInner, 0, 2, "", 3),
             field("vignetteOuter", "暗角外径", &PostProcess::vignetteOuter, 0.05, 3, "", 3)}));
        registry.setPresentation(PostProcess::kTypeId, {"Post-Process Volume", "Rendering"});
        registry.addValidation(PostProcess::kTypeId, [](const Json& data) {
            PostProcess window;
            window.startSeconds = data.at("startSeconds").get<float>();
            window.durationSeconds = data.at("durationSeconds").get<float>();
            window.fadeInSeconds = data.at("fadeInSeconds").get<float>();
            window.fadeOutSeconds = data.at("fadeOutSeconds").get<float>();
            window.periodSeconds = data.at("periodSeconds").get<float>();
            if (!ecs::validVolumeWindow(window))
                throw std::invalid_argument("Post-process fades must fit the active interval and repeat period");
        });
    }
    {
        using T = AtmosphereComponent;
        auto sun = field("sunDirection", "太阳方向", &T::sunDirection, -1, 1, "", 4);
        sun.directionAngles = true;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(
            T::kTypeId, T::kVersion,
            {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
             field("driveDirectionalLight", "同步节点方向光", &T::driveDirectionalLight, 0, 1, "", 0),
             field("planetRadiusMeters", "行星半径", &T::planetRadiusMeters, 1, 1e+09, "m", 0),
             field("rayleighMaximumAltitudeMeters", "瑞利散射上限", &T::rayleighMaximumAltitudeMeters, 1, 1000000,
                   "m", 0),
             field("mieMaximumAltitudeMeters", "气溶胶上限", &T::mieMaximumAltitudeMeters, 1, 1000000, "m", 0),
             field("fogBaseMeters", "海雾基准高度", &T::fogBaseMeters, -500, 2000, "m", 1),
             field("fogTopMeters", "海雾顶部高度", &T::fogTopMeters, 1, 10000, "m", 1),
             field("fogMeanFreePathMeters", "海雾平均自由程", &T::fogMeanFreePathMeters, 1, 100000, "m", 1),
             field("fogAnisotropy", "海雾各向异性", &T::fogAnisotropy, -0.9, 0.9, "", 2),
             field("fogTint", "海雾色调", &T::fogTint, 0, 1, "", 3),
             field("atmosphereHeightMeters", "大气层厚度", &T::atmosphereHeightMeters, 1, 1e+09, "m", 0),
             field("rayleighScaleHeightMeters", "瑞利散射标高", &T::rayleighScaleHeightMeters, 1, 1e+09, "m", 0),
             field("mieScaleHeightMeters", "米氏散射标高", &T::mieScaleHeightMeters, 1, 1e+09, "m", 0),
             field("rayleighScatteringPerMeter", "瑞利散射系数", &T::rayleighScatteringPerMeter, 0, 1, "m⁻¹", 9),
             field("mieScatteringPerMeter", "米氏散射系数", &T::mieScatteringPerMeter, 0, 1, "m⁻¹", 9),
             field("mieAbsorptionPerMeter", "米氏吸收系数", &T::mieAbsorptionPerMeter, 0, 1, "m⁻¹", 9),
             field("mieAnisotropy", "米氏散射各向异性", &T::mieAnisotropy, -0.99, 0.99, "", 2),
             field("ozoneAbsorptionPerMeter", "臭氧吸收系数", &T::ozoneAbsorptionPerMeter, 0, 1, "m⁻¹", 9),
             field("ozoneCenterMeters", "臭氧层中心高度", &T::ozoneCenterMeters, 0, 1e+09, "m", 0),
             field("ozoneHalfWidthMeters", "臭氧层半宽", &T::ozoneHalfWidthMeters, 1, 1e+09, "m", 0),
             std::move(sun),
             field("sunDiskRadiusDegrees", "日轮角半径", &T::sunDiskRadiusDegrees, 0.05, 12, "°", 3),
             field("solarIrradiance", "太阳辐照度", &T::solarIrradiance, 0, 10000, "W/m²", 3),
             field("groundAlbedo", "地表反照率", &T::groundAlbedo, 0, 1, "", 3)}));
        registry.setPresentation(T::kTypeId, {"Atmosphere", "Rendering"});
    }
    {
        using T = OceanSurfaceComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(
            T::kTypeId, T::kVersion,
            {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
             field("swellCount", "主涌波列数", &T::swellCount, 4, 6, "", 0),
             field("swellLongestMeters", "最长主涌波长", &T::swellLongestMeters, 40, 500, "m", 1),
             field("swellShortestMeters", "最短主涌波长", &T::swellShortestMeters, 12, 180, "m", 1),
             field("swellStrength", "主涌强度", &T::swellStrength, 0, 3, "", 2),
             field("swellSteepness", "主涌陡度", &T::swellSteepness, 0, 1.5, "", 2),
             field("waterDepthMeters", "海床深度", &T::waterDepthMeters, 0.2, 1000, "m", 1),
             field("fetchMeters", "风区长度", &T::fetchMeters, 100, 1000000, "m", 0),
             field("peakEnhancement", "峰值增强", &T::peakEnhancement, 1, 8, "", 2),
             field("secondarySwellWeight", "次生涌浪权重", &T::secondarySwellWeight, 0, 1, "", 2),
             field("secondaryDirectionDegrees", "次生谱方向偏差", &T::secondaryDirectionDegrees, -180, 180, "°",
                   1),
             field("choppiness", "浪峰锐度", &T::choppiness, 0, 2.5, "", 2),
             field("shortWaveFadeMeters", "短波衰减长度", &T::shortWaveFadeMeters, 0, 5, "m", 2),
             field("foamPersistence", "泡沫持续时间", &T::foamPersistence, 0.02, 10, "s", 2),
             field("foamCoverage", "白沫覆盖倍率", &T::foamCoverage, 0, 4, "", 2),
             field("foamThreshold", "白沫折叠阈值", &T::foamThreshold, 0.2, 1.25, "", 2),
             field("foamLaceScale", "白沫蕾丝尺度", &T::foamLaceScale, 0.25, 4, "", 2),
             field("contactFoamStrength", "接触白沫强度", &T::contactFoamStrength, 0, 3, "", 2),
             field("absorptionDistance", "海水吸收距离", &T::absorptionDistance, 0.05, 150, "m", 2),
             field("surfaceRoughness", "水面粗糙度", &T::surfaceRoughness, 0.025, 1, "", 3),
             field("skyReflectionStrength", "天空反射强度", &T::skyReflectionStrength, 0, 1, "", 2),
             field("refractionColor", "海水透射色", &T::refractionColor, 0.001, 1, "", 3),
             field("scatteringColor", "海水散射色", &T::scatteringColor, 0, 1, "", 3),
             field("heightScattering", "波高散射", &T::heightScattering, 0, 2, "", 2),
             field("displacementScattering", "位移散射", &T::displacementScattering, 0, 2, "", 2),
             field("directLightTipScattering", "浪尖直射散射", &T::directLightTipScattering, 0, 3, "", 2),
             field("directLightBodyScattering", "波体直射散射", &T::directLightBodyScattering, 0, 3, "", 2),
             field("waterLevelMeters", "水位", &T::waterLevelMeters, -10000, 10000, "m", 2),
             field("windSpeedMetersPerSecond", "海面风速", &T::windSpeedMetersPerSecond, 0, 100, "m/s", 2),
             field("windDirectionDegrees", "风向", &T::windDirectionDegrees, -180, 180, "°", 1),
             field("waveHeightMeters", "浪高", &T::waveHeightMeters, 0, 30, "m", 2),
             field("patchLengthMeters", "基础级联边长", &T::patchLengthMeters, 1, 8192, "m", 1),
             field("cascadeCount", "级联数", &T::cascadeCount, 3, 4, "", 0),
             field("seed", "频谱种子", &T::seed, 0, 4294967295, "", 0)}));
        registry.setPresentation(T::kTypeId, {"Ocean", "Rendering"});
    }
    {
        using T = WaterMediumComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(
            T::kTypeId, T::kVersion,
            {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
             field("boundedByOcean", "以海面为界", &T::boundedByOcean, 0, 1, "", 0),
             field("absorptionPerMeter", "吸收系数", &T::absorptionPerMeter, 0, 10, "m⁻¹", 5),
             field("scatteringPerMeter", "散射系数", &T::scatteringPerMeter, 0, 10, "m⁻¹", 5),
             field("ambientRadiance", "环境入射辐亮度", &T::ambientRadiance, 0, 20),
             field("refractiveIndex", "折射率", &T::refractiveIndex, 1, 2, "", 4),
             field("windowSlopeScale", "水下折射窗波面斜率倍率", &T::windowSlopeScale, 0, 1, "", 3),
             field("maxDistanceMeters", "最大积分距离", &T::maxDistanceMeters, .1, 10000, "m"),
             field("heightFalloff", "高度衰减系数", &T::heightFalloff, 0, 5, "m⁻¹", 4),
             field("referenceHeightMeters", "参考高度", &T::referenceHeightMeters, -10000, 10000, "m"),
             field("volumeCenter", "局部体积中心", &T::volumeCenter, -100000, 100000, "m"),
             field("volumeRadii", "局部体积半轴", &T::volumeRadii, .01, 10000, "m"),
             field("volumeDensity", "附加密度倍率", &T::volumeDensity, 0, 100),
             field("sunScatter", "太阳体积光强度", &T::sunScatter, 0, 20),
             field("spotScatter", "聚光灯体积光强度", &T::spotScatter, 0, 20),
             field("sunAnisotropy", "太阳散射方向性", &T::sunAnisotropy, -.85, .85),
             field("spotAnisotropy", "聚光灯散射方向性", &T::spotAnisotropy, -.85, .85),
             field("lightSteps", "每束光采样数", &T::lightSteps, 4, 64, "", 0),
             field("fullResolution", "全分辨率散射", &T::fullResolution, 0, 1, "", 0),
             field("volumeShadows", "体积内投影", &T::volumeShadows, 0, 1, "", 0),
             field("causticStrength", "焦散强度", &T::causticStrength, 0, 3),
             field("causticDepthMeters", "焦散参考深度", &T::causticDepthMeters, 1, 50, "m"),
             field("snowDensity", "海雪数量密度", &T::snowDensity, 0, 8, "1/m³"),
             field("snowBrightness", "海雪亮度", &T::snowBrightness, 0, 8),
             field("driftMetersPerSecond", "颗粒漂移速度", &T::driftMetersPerSecond, -5, 5, "m/s"),
             field("wideGlow", "水下宽辉光", &T::wideGlow, 0, 1),
             field("defocusPixels", "水下弥散圈半径", &T::defocusPixels, 0, 6, "px"),
             field("focusDistanceMeters", "水下对焦距离", &T::focusDistanceMeters, .1, 1000, "m"),
             field("vignette", "水下暗角", &T::vignette, 0, 1),
             field("diagnostic", "介质诊断视图", &T::diagnostic, 0, 7, "", 0)}));
        registry.setPresentation(T::kTypeId, {"Water Medium", "环境渲染"});
    }
    {
        using T = ShorelineComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(
            T::kTypeId, T::kVersion,
            {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
             field("depthMeters", "浅水深度", &T::depthMeters, .05, 8, "m", 2),
             field("foamStrength", "碎浪强度", &T::foamStrength, 0, 3, "", 2),
             field("bottomVisibility", "底床可见度", &T::bottomVisibility, 0, 1, "", 2),
             field("swashPeriodSeconds", "浪舌周期", &T::swashPeriodSeconds, .5, 30, "s", 2),
             field("beachGrade", "滩面坡度", &T::beachGrade, 0, .45, "", 3),
             field("landwardDegrees", "向岸方位", &T::landwardDegrees, -360, 360, "°", 2),
             field("shorelineOffsetMeters", "岸线偏移", &T::shorelineOffsetMeters, -100000, 100000, "m", 2),
             field("runupMeters", "上冲距离", &T::runupMeters, .1, 12, "m", 2),
             field("primaryBend", "主岸弯参数", &T::primaryBend, -1000, 1000, "", 3),
             field("secondaryBend", "次岸弯参数", &T::secondaryBend, -1000, 1000, "", 3)}));
        registry.setPresentation(T::kTypeId, {"Shoreline", "环境渲染"});
    }
    {
        using T = ShoreObstacleComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(
            T::kTypeId, T::kVersion, {field("enabled", "参与浅水阻流", &T::enabled, 0, 1, "", 0)}));
        registry.setPresentation(T::kTypeId, {"Shore Obstacle", "环境渲染"});
    }
    {
        using T = VolumetricCloudComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(
            T::kTypeId, T::kVersion,
            {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
             field("earthCurvature", "地球曲率", &T::earthCurvature, 0, 1, "", 0),
             field("planetRadiusMeters", "云层参考半径", &T::planetRadiusMeters, 10000, 1000000000, "m", 0),
             field("densityMultiplier", "密度倍率", &T::densityMultiplier, 0, 5, "", 3),
             field("altitudeDistortion", "高度扭曲", &T::altitudeDistortion, 0, 1, "", 2),
             field("powderEffectIntensity", "粉末效应强度", &T::powderEffectIntensity, 0, 1, "", 2),
             field("multiScattering", "多次散射权重", &T::multiScattering, 0, 1, "", 2),
             field("scatteringTint", "散射色调", &T::scatteringTint, 0, 1, "", 3),
             field("shadowSpanMeters", "云影覆盖边长", &T::shadowSpanMeters, 100, 100000, "m", 0),
             field("lightSteps", "光照步数", &T::lightSteps, 1, 16, "", 0),
             field("baseAltitudeMeters", "云底高度", &T::baseAltitudeMeters, 0, 30000, "m", 0),
             field("layerThicknessMeters", "云层厚度", &T::layerThicknessMeters, 1, 20000, "m", 0),
             field("coverage", "云量", &T::coverage, 0, 1, "", 3),
             field("shapeScale", "云形水平尺度倍率", &T::shapeScale, 0.25, 4, "", 2),
             field("extinctionPerMeter", "消光系数", &T::extinctionPerMeter, 0, 1, "m⁻¹", 6),
             field("windSpeedMetersPerSecond", "云层风速", &T::windSpeedMetersPerSecond, 0, 150, "m/s", 1),
             field("windDirectionDegrees", "风向", &T::windDirectionDegrees, -180, 180, "°", 1),
             field("historyWeight", "历史帧权重", &T::historyWeight, 0, 0.99, "", 3),
             field("maxSteps", "最大步数", &T::maxSteps, 8, 256, "", 0)}));
        registry.setPresentation(T::kTypeId, {"Volumetric Clouds", "Rendering"});
    }
    registry.addValidation(OceanSurfaceComponent::kTypeId, [](const Json& data) {
        if (data.at("swellShortestMeters").get<float>() > data.at("swellLongestMeters").get<float>())
            throw std::invalid_argument("Shortest swell exceeds longest swell wavelength");
    });
    registry.addValidation(AtmosphereComponent::kTypeId, [](const Json& data) {
        if (data.at("atmosphereHeightMeters").get<float>() > data.at("planetRadiusMeters").get<float>())
            throw std::invalid_argument("Atmosphere thickness exceeds the planet radius");
        if (data.at("fogTopMeters").get<float>() <= data.at("fogBaseMeters").get<float>())
            throw std::invalid_argument("Fog top must exceed its base");
        const auto direction = data.at("sunDirection").get<std::array<float, 3>>();
        float lengthSquared = 0.F;
        for (const float axis : direction)
            lengthSquared += axis * axis;
        if (std::abs(lengthSquared - 1.F) > .002F)
            throw std::invalid_argument("Atmosphere sun direction must be normalized");
    });
}

void registerIndirectLightComponents(ComponentRegistry& registry) {
    using Grid = scene::IndirectLightGrid;
    registry.registerRenderComponent<Grid>(reflection::reflectedType<Grid>(
        Grid::kTypeId, Grid::kVersion,
        {field("enabled", "启用", &Grid::enabled, 0, 1, "", 0),
         field("spacing", "探针间距", &Grid::spacing, .05, 100, "m"),
         field("sizeX", "横向探针数", &Grid::sizeX, 2, 64, "", 0),
         field("sizeY", "垂直探针数", &Grid::sizeY, 2, 64, "", 0),
         field("sizeZ", "纵向探针数", &Grid::sizeZ, 2, 64, "", 0),
         field("bounces", "漫反射次数", &Grid::bounces, 1, 3, "", 0),
         field("intensity", "间接光强度", &Grid::intensity, 0, 16),
         field("responseSeconds", "响应时间", &Grid::responseSeconds, 0, 10, "s")}));
    registry.setPresentation(Grid::kTypeId, {"Indirect Light Grid", "环境渲染"});
    using Patch = scene::DiffuseReflector;
    registry.registerRenderComponent<Patch>(
        reflection::reflectedType<Patch>(Patch::kTypeId, Patch::kVersion,
                                         {field("enabled", "启用", &Patch::enabled, 0, 1, "", 0),
                                          field("width", "宽度", &Patch::width, .01, 2000, "m"),
                                          field("height", "高度", &Patch::height, .01, 2000, "m"),
                                          field("albedo", "漫反射率", &Patch::albedo, 0, 1),
                                          field("emission", "线性自发光", &Patch::emission, 0, 65504)}));
    registry.setPresentation(Patch::kTypeId, {"Diffuse Reflector", "环境渲染"});
    using Blocker = scene::IndirectLightBlocker;
    registry.registerRenderComponent<Blocker>(
        reflection::reflectedType<Blocker>(Blocker::kTypeId, Blocker::kVersion,
                                           {field("enabled", "启用", &Blocker::enabled, 0, 1, "", 0),
                                            field("offset", "局部中心", &Blocker::offset, -10000, 10000, "m"),
                                            field("radius", "遮挡半径", &Blocker::radius, .01, 100, "m"),
                                            field("opacity", "遮挡强度", &Blocker::opacity, 0, 1)}));
    registry.setPresentation(Blocker::kTypeId, {"Indirect Light Blocker", "环境渲染"});
}

void registerParticleEmitter(ComponentRegistry& registry) {
    using T = scene::ParticleEmitter;
    registry.registerRenderComponent<T>(reflection::reflectedType<T>(
        T::kTypeId, T::kVersion,
        {field("enabled", "启用", &T::enabled, 0, 1),
         field("prewarm", "预热", &T::prewarm, 0, 1),
         field("billboard", "面向相机", &T::billboard, 0, 1),
         field("upright", "保持竖直", &T::upright, 0, 1),
         field("alignDirection", "网格朝向发射方向", &T::alignDirection, 0, 1),
         field("atlasFrames", "每槽图集帧数", &T::atlasFrames, 1, 64),
         field("atlasCycles", "寿命内图集周期数", &T::atlasCycles, .001, 256),
         field("displacementClip", "归一化位移曲线索引", &T::displacementClip, -1, 255),
         field("birthSource", "出生事件源节点", &T::birthSource, 0, 0),
         field("sourceSlots", "父发射器槽数", &T::sourceSlots, 1, 4096),
         field("inheritSize", "继承出生时父粒子尺寸", &T::inheritSize, 0, 1),
         field("scalable", "随质量缩减", &T::scalable, 0, 1),
         field("seed", "随机种子", &T::seed, 0, 2147483647),
         field("clockNode", "动画时钟节点", &T::clockNode, 0, 0),
         field("speed", "时钟倍率", &T::speed, 0, 16),
         field("delay", "发射延时", &T::delay, 0, 86400),
         field("lifetime", "寿命", &T::lifetime, .001, 3600),
         field("lifetimeMin", "最短寿命", &T::lifetimeMin, 0, 3600),
         field("rate", "每秒发射量", &T::rate, 0, 4096),
         field("period", "爆发循环时长", &T::period, 0, 86400),
         field("interval", "爆发间隔", &T::interval, .001, 86400),
         field("cycles", "爆发轮数", &T::cycles, 1, 4096),
         field("count", "每次粒子数", &T::count, 1, 4096),
         field("origin", "发射中心", &T::origin, -10000, 10000),
         field("extent", "发射区域", &T::extent, 0, 10000),
         field("direction", "发射方向", &T::direction, -1, 1),
         field("velocity", "速度", &T::velocity, -1000, 1000),
         field("acceleration", "加速度", &T::acceleration, -1000, 1000),
         field("worldAcceleration", "世界空间加速度", &T::worldAcceleration, 0, 1),
         field("speedMin", "最低初速", &T::speedMin, 0, 1000),
         field("speedMax", "最高初速", &T::speedMax, 0, 1000),
         field("spread", "方向随机量", &T::spread, 0, 1),
         field("drag", "初速衰减", &T::drag, 0, 100),
         field("orbit", "绕纵轴角速度", &T::orbit, -100, 100),
         field("noise", "扰动幅度", &T::noise, 0, 100),
         field("frequency", "扰动频率", &T::frequency, 0, 100),
         field("sizeMin", "最小尺寸", &T::sizeMin, .0001, 10000),
         field("sizeMax", "最大尺寸", &T::sizeMax, .0001, 10000),
         field("spin", "自转角速度", &T::spin, -100, 100),
         field("spinWave", "旋转摆幅", &T::spinWave, -100, 100),
         field("spinCycles", "摆动次数", &T::spinCycles, 0, 100),
         field("tilt", "初始倾角", &T::tilt, 0, 3.142),
         field("randomRoll", "随机转角", &T::randomRoll, 0, 3.142),
         field("grow", "放大时长占比", &T::grow, 0, 1),
         field("shrink", "缩小时长占比", &T::shrink, 0, 1),
         field("fadeIn", "淡入时长占比", &T::fadeIn, 0, 1),
         field("fadeOut", "淡出时长占比", &T::fadeOut, 0, 1),
         field("pulse", "脉动幅度", &T::pulse, -.99, .99),
         field("pulseHz", "脉动频率", &T::pulseHz, 0, 100),
         field("flight", "父粒子飞行时长", &T::flight, 0, 3600),
         field("launchRadius", "发射盘半径", &T::launchRadius, 0, 5000),
         field("launchVelocity", "父粒子速度", &T::launchVelocity, -1000, 1000),
         field("launchAcceleration", "父粒子加速度", &T::launchAcceleration, -1000, 1000),
         field("launchSpread", "发射速度扰动", &T::launchSpread, 0, 1000),
         field("launches", "每轮发射组数", &T::launches, 1, 256)}));
    registry.setPresentation(T::kTypeId, {"Particle System", "Effects"});
    registry.addValidation(T::kTypeId, [](const nlohmann::json& data) {
        if (data.at("clockNode").get_ref<const std::string&>().size() > 256 ||
            data.at("lifetimeMin").get<float>() > data.at("lifetime").get<float>() ||
            data.at("speedMin").get<float>() > data.at("speedMax").get<float>() ||
            data.at("sizeMin").get<float>() > data.at("sizeMax").get<float>())
            throw std::invalid_argument("Invalid particle clock, speed or size range");
        const auto& source = data.at("birthSource").get_ref<const std::string&>();
        if (source.size() > 256 || (source.empty() && (data.at("sourceSlots") != 1 || data.at("inheritSize").get<bool>())) ||
            (!source.empty() && (data.at("prewarm").get<bool>() || data.at("rate").get<float>() <= 0.F ||
                                 data.at("speed").get<float>() <= 0.F)) ||
            (data.at("billboard").get<bool>() ? data.at("alignDirection").get<bool>() : data.at("upright").get<bool>()))
            throw std::invalid_argument("Invalid particle facing or birth source");
        if (data.at("rate").get<float>() > 0.F) return;
        const auto period = data.at("period").get<float>();
        const auto cycles = data.at("cycles").get<unsigned>();
        if (cycles * data.at("count").get<std::uint64_t>() * data.at("launches").get<unsigned>() *
                data.at("atlasFrames").get<unsigned>() > 4096 ||
            (period > 0.F && (data.at("interval").get<float>() * (cycles - 1) >= period ||
                              data.at("lifetime").get<float>() > period)))
            throw std::invalid_argument("Invalid particle burst schedule or capacity");
    });
}

void registerGranularSurface(ComponentRegistry& registry) {
    using T = scene::GranularSurface;
    registry.registerRenderComponent<T>(reflection::reflectedType<T>(
        T::kTypeId, T::kVersion,
        {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
         field("heightResource", "高度网格资源", &T::heightResource, 0, 0),
         reflection::withReference(field("actor", "交互节点", &T::actor, 0, 0), "node"),
         field("recoverySeconds", "回填时间常数", &T::recoverySeconds, .25, 120, "s"),
         field("smoothing", "单步扩散权重", &T::smoothing, 0, .2, "", 5),
         field("depth", "压入深度", &T::depth, .002, .12, "m"),
         field("rippleScale", "风纹频率倍率", &T::rippleScale, .25, 8),
         field("rippleStrength", "风纹强度", &T::rippleStrength, 0, 3),
         field("sparkle", "砂粒反光", &T::sparkle, 0, 4),
         field("spray", "扬尘强度", &T::spray, 0, 3),
         field("driftDensity", "贴地风沙浓度", &T::driftDensity, 0, 2),
         field("windSpeedMetersPerSecond", "地表风速", &T::windSpeedMetersPerSecond, 0, 25, "m/s", 2),
         field("windDirectionDegrees", "地表风向", &T::windDirectionDegrees, -180, 180, "°", 1),
         field("hazeDistance", "风尘能见距离", &T::hazeDistance, 5, 250, "m"),
         field("lightColor", "受光面颜色", &T::lightColor, 0, 8),
         field("shadeColor", "背光面颜色", &T::shadeColor, 0, 8),
         field("hazeColor", "风尘颜色", &T::hazeColor, 0, 8)}));
    registry.setPresentation(T::kTypeId, {"Granular Surface", "环境渲染"});
    registry.addValidation(T::kTypeId, [](const Json& data) {
        for (const auto* key : {"heightResource", "actor"})
            if (data.at(key).get_ref<const std::string&>().size() > 256)
                throw std::invalid_argument("Granular surface reference is too long");
    });
}

void registerMeshStrands(ComponentRegistry& registry) {
    using T = scene::MeshStrands;
    registry.registerRenderComponent<T>(reflection::reflectedType<T>(
        T::kTypeId, T::kVersion,
        {field("enabled", "启用", &T::enabled, 0, 1, "", 0),
         field("groomMap", "读取顶点毛色、长度和梳向", &T::groomMap, 0, 1, "", 0),
         field("capacity", "毛根容量", &T::capacity, 1, T::maxRoots, "", 0),
         field("guides", "引导丝数", &T::guides, 1, T::maxGuides, "", 0),
         field("seed", "分布种子", &T::seed, 0, 16777215, "", 0),
         field("segments", "曲线段数", &T::segments, 2, 8, "", 0),
         field("density", "可见密度", &T::density, 0, 1),
         field("length", "毛长", &T::length, .0001, 2, "m", 5),
         field("diameter", "根部直径", &T::diameter, .00001, .1, "m", 5),
         field("clumping", "成簇程度", &T::clumping, 0, 1),
         field("stiffness", "回弹刚度", &T::stiffness, 0, 1),
         field("wind", "世界风向量", &T::wind, -4, 4),
         field("brush", "笔刷横纵坐标和压力", &T::brush, 0, 1),
         field("brushRadius", "笔刷半径占画面高度", &T::brushRadius, .005, 1),
         field("tint", "毛色乘数", &T::tint, 0, 8),
         field("tipTint", "毛尖色乘数", &T::tipTint, 0, 8),
         field("rootShade", "根部亮度", &T::rootShade, 0, 1),
         field("specular", "双峰高光", &T::specular, 0, 3),
         field("transmission", "背光透射", &T::transmission, 0, 3),
         field("roughness", "纵向粗糙度", &T::roughness, .05, 1),
         field("view", "分层视图", &T::view, 0, 4, "", 0),
         field("reveal", "毛发显示范围", &T::reveal, 0, 1)}));
    registry.setPresentation(T::kTypeId, {"Mesh Strands", "Rendering"});
}

void registerPlanarReflector(ComponentRegistry& registry) {
    using Plane = scene::PlanarReflector;
    registry.registerRenderComponent<Plane>(reflection::reflectedType<Plane>(
        Plane::kTypeId, Plane::kVersion,
        {field("enabled", "启用", &Plane::enabled, 0, 1, "", 0),
         field("markedOnly", "仅反射标记物体", &Plane::markedOnly, 0, 1, "", 0),
         field("width", "宽度", &Plane::width, .01, 2000, "m"),
         field("height", "高度", &Plane::height, .01, 2000, "m"),
         field("resolutionScale", "分辨率比例", &Plane::resolutionScale, .125, 1),
         field("clipBias", "裁剪偏移", &Plane::clipBias, 0, 1, "m"),
         field("receiverThickness", "接收容差", &Plane::receiverThickness, .001, 1, "m"),
         field("normalThreshold", "法线余弦下限", &Plane::normalThreshold, .1, 1),
         field("maxRoughness", "最大粗糙度", &Plane::maxRoughness, .01, 1),
         field("strength", "反射权重", &Plane::strength, 0, 1),
         field("filterRadius", "最大滤波半径", &Plane::filterRadius, 0, 12, "px"),
         field("maxDistance", "反射距离", &Plane::maxDistance, .1, 1000, "m")}));
    registry.setPresentation(Plane::kTypeId, {"Planar Reflection", "Rendering"});
    using Source = scene::PlanarSource;
    registry.registerRenderComponent<Source>(reflection::reflectedType<Source>(
        Source::kTypeId, Source::kVersion, {field("enabled", "参与镜面反射", &Source::enabled, 0, 1, "", 0)}));
    registry.setPresentation(Source::kTypeId, {"Planar Reflection Source", "环境渲染"});
}
} // namespace

void registerRenderComponents(ComponentRegistry& registry) {
    registerEnvironmentComponents(registry);
    registerGranularSurface(registry);
    registerIndirectLightComponents(registry);
    registerMeshStrands(registry);
    registerPlanarReflector(registry);
    registerParticleEmitter(registry);
}
} // namespace azurerender
