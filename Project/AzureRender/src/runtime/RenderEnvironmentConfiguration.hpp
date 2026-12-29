#pragma once

#include "reflection/Registry.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender {

inline constexpr char kRenderEnvironmentType[] = "azure.render-environment";

inline const reflection::Registry& renderEnvironmentRegistry() {
    static const auto registry = [] {
        using reflection::property;
        using reflection::withEditor;
        reflection::Registry result;
        result.addType(reflection::reflectedType<RenderSettings>(kRenderEnvironmentType, 1, {
            withEditor(property("skyMode", "天空背景", &RenderSettings::sky, &SkySettings::mode, 0, 2), "", 0, false),
            withEditor(property("skyColor", "背景颜色", &RenderSettings::sky, &SkySettings::color, 0, 1), "linear RGB", 3, false),
            withEditor(property("skyIntensity", "天空亮度", &RenderSettings::sky, &SkySettings::intensity, 0, 32), "", 3, false),
            withEditor(property("skyRotation", "天空朝向", &RenderSettings::sky, &SkySettings::rotationDegrees, -360, 360), "deg", 1, false),
            withEditor(property("exposure", "曝光", static_cast<GradeSettings RenderSettings::*>(&RenderSettings::grade), &GradeSettings::exposureEv, -8, 8), "EV", 2, false),
        }));
        return result;
    }();
    return registry;
}

inline const reflection::Property& renderEnvironmentProperty(const std::string& name) {
    for (const auto& field : renderEnvironmentRegistry().type(kRenderEnvironmentType).properties)
        if (field.name == name) return field;
    throw std::invalid_argument("Unknown render environment field: " + name);
}

inline reflection::Json encodeRenderEnvironment(const RenderSettings& settings) {
    return renderEnvironmentRegistry().encode(kRenderEnvironmentType, &settings).at("data");
}

inline void decodeRenderEnvironment(RenderSettings& settings, const reflection::Json& settingsFields) {
    const auto& registry = renderEnvironmentRegistry();
    const auto& type = registry.type(kRenderEnvironmentType);
    auto data = reflection::Json::object();
    for (const auto& field : type.properties)
        if (settingsFields.contains(field.name)) data[field.name] = settingsFields.at(field.name);
    if (!data.empty())
        registry.decode(type.name, &settings, {{"type",type.name},{"version",type.version},{"data",data}});
}

inline reflection::Json describeRenderEnvironment() {
    const auto& type = renderEnvironmentRegistry().type(kRenderEnvironmentType);
    const auto defaults = encodeRenderEnvironment(RenderSettings{});
    auto fields = reflection::Json::array();
    for (const auto& field : type.properties) {
        fields.push_back({{"name",field.name},{"label",field.label},{"kind",static_cast<int>(field.kind)},
                          {"minimum",field.minimum},{"maximum",field.maximum},{"unit",field.unit},
                          {"precision",field.precision},{"default",defaults.at(field.name)}});
    }
    return {{"type",type.name},{"version",type.version},{"renderSettingsVersion",RenderSettings::kSchemaVersion},
            {"properties",fields}};
}

}  // namespace azurerender
