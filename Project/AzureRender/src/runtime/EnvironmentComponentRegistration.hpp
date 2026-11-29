#pragma once

#include "runtime/ComponentRegistry.hpp"
#include "runtime/EnvironmentComponents.hpp"

namespace azurerender {

inline void registerEnvironmentComponents(ComponentRegistry& registry) {
    const auto field = [](const char* name, const char* label, auto member, double low, double high,
                          const char* unit, unsigned precision) {
        return reflection::withEditor(reflection::property(name, label, member, low, high), unit, precision, true);
    };
    {
        using T = AtmosphereComponent;
        auto sun = field("sunDirection", "太阳方向", &T::sunDirection, -1, 1, "", 4);
        sun.directionAngles = true;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(T::kTypeId, T::kVersion, {
            field("enabled", "启用", &T::enabled, 0, 1, "", 0),
            field("planetRadiusMeters", "行星半径", &T::planetRadiusMeters, 1, 1e+09, "m", 0),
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
            field("solarIrradiance", "太阳辐照度", &T::solarIrradiance, 0, 10000, "W/m²", 3),
            field("groundAlbedo", "地表反照率", &T::groundAlbedo, 0, 1, "", 3)
        }));
        registry.setPresentation(T::kTypeId, {"物理大气", "环境渲染"});
    }
    {
        using T = OceanSurfaceComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(T::kTypeId, T::kVersion, {
            field("enabled", "启用", &T::enabled, 0, 1, "", 0),
            field("waterLevelMeters", "水位", &T::waterLevelMeters, -10000, 10000, "m", 2),
            field("windSpeedMetersPerSecond", "海面风速", &T::windSpeedMetersPerSecond, 0, 100, "m/s", 2),
            field("windDirectionDegrees", "风向", &T::windDirectionDegrees, -180, 180, "°", 1),
            field("waveHeightMeters", "浪高", &T::waveHeightMeters, 0, 30, "m", 2),
            field("patchLengthMeters", "基础级联边长", &T::patchLengthMeters, 8, 8192, "m", 1),
            field("cascadeCount", "级联数", &T::cascadeCount, 3, 4, "", 0),
            field("seed", "频谱种子", &T::seed, 0, 4294967295, "", 0)
        }));
        registry.setPresentation(T::kTypeId, {"海面", "环境渲染"});
    }
    {
        using T = VolumetricCloudComponent;
        registry.registerRenderComponent<T>(reflection::reflectedType<T>(T::kTypeId, T::kVersion, {
            field("enabled", "启用", &T::enabled, 0, 1, "", 0),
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
            field("extinctionPerMeter", "消光系数", &T::extinctionPerMeter, 0, 1, "m⁻¹", 6),
            field("windSpeedMetersPerSecond", "云层风速", &T::windSpeedMetersPerSecond, 0, 150, "m/s", 1),
            field("windDirectionDegrees", "风向", &T::windDirectionDegrees, -180, 180, "°", 1),
            field("historyWeight", "历史帧权重", &T::historyWeight, 0, 0.99, "", 3),
            field("maxSteps", "最大步数", &T::maxSteps, 8, 256, "", 0)
        }));
        registry.setPresentation(T::kTypeId, {"体积云", "环境渲染"});
    }
    registry.addValidation(AtmosphereComponent::kTypeId, [](const Json& data) {
        if (data.at("atmosphereHeightMeters").get<float>() > data.at("planetRadiusMeters").get<float>())
            throw std::invalid_argument("Atmosphere thickness exceeds the planet radius");
        const auto direction = data.at("sunDirection").get<std::array<float,3>>();
        float lengthSquared = 0.F;
        for (const float axis : direction) lengthSquared += axis * axis;
        if (std::abs(lengthSquared - 1.F) > .002F)
            throw std::invalid_argument("Atmosphere sun direction must be normalized");
    });
}

}  // namespace azurerender
