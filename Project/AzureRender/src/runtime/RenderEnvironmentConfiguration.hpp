#pragma once

#include "reflection/Registry.hpp"
#include "render/RenderSettings.hpp"

namespace azurerender {

inline constexpr char kRenderEnvironmentType[] = "azure.render-environment";

inline constexpr char kWorldEnvironmentType[] = "azure.world-environment";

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
        result.addType(reflection::reflectedType<WorldEnvironment>(kWorldEnvironmentType, WorldEnvironment::kSchemaVersion, {
            withEditor(property("studioLight", "工作室环境", &WorldEnvironment::studioLight, 0, 120), "", 0, false),
            withEditor(property("backgroundExposure", "背景曝光", &WorldEnvironment::backgroundExposure, -8, 8), "EV", 2, false),
            withEditor(property("backgroundBlur", "背景模糊", &WorldEnvironment::backgroundBlur, 0, 1), "", 3, false),
            withEditor(property("backgroundOpacity", "不透明度", &WorldEnvironment::backgroundOpacity, 0, 1), "", 3, false),
        }));
        return result;
    }();
    return registry;
}

inline const reflection::Property& renderEnvironmentProperty(const std::string& name,
                                                              const char* type = kRenderEnvironmentType) {
    for (const auto& field : renderEnvironmentRegistry().type(type).properties)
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

inline reflection::Json encodeWorldEnvironment(const WorldEnvironment& world) {
    auto data = renderEnvironmentRegistry().encode(kWorldEnvironmentType, &world).at("data");
    data["schemaVersion"] = WorldEnvironment::kSchemaVersion;
    return data;
}

inline void decodeWorldEnvironment(WorldEnvironment& world, const reflection::Json& fields) {
    if (!fields.is_object() || !fields.contains("schemaVersion") || !fields.at("schemaVersion").is_number_integer() ||
        fields.at("schemaVersion") != WorldEnvironment::kSchemaVersion)
        throw std::invalid_argument("Expected worldEnvironment version 1");
    auto data = fields;
    data.erase("schemaVersion");
    auto next = world;
    renderEnvironmentRegistry().decode(kWorldEnvironmentType, &next,
        {{"type",kWorldEnvironmentType},{"version",WorldEnvironment::kSchemaVersion},{"data",std::move(data)}});
    if (world.studioLight != next.studioLight) next.radiance.reset();
    world = std::move(next);
}

inline reflection::Json describeEnvironmentFields(const reflection::Type& type, const reflection::Json& defaults) {
    auto fields = reflection::Json::array();
    for (const auto& field : type.properties) {
        fields.push_back({{"name",field.name},{"label",field.label},{"kind",static_cast<int>(field.kind)},
                          {"minimum",field.minimum},{"maximum",field.maximum},{"unit",field.unit},
                          {"precision",field.precision},{"default",defaults.at(field.name)}});
    }
    return fields;
}

inline reflection::Json describeRenderEnvironment() {
    const auto& registry = renderEnvironmentRegistry();
    const auto& type = registry.type(kRenderEnvironmentType);
    const auto& world = registry.type(kWorldEnvironmentType);
    const auto defaults = encodeWorldEnvironment({});
    return {{"type",type.name},{"version",type.version},{"renderSettingsVersion",RenderSettings::kSchemaVersion},
            {"properties",describeEnvironmentFields(type, encodeRenderEnvironment(RenderSettings{}))},
            {"worldEnvironment",defaults},{"worldProperties",describeEnvironmentFields(world,defaults)}};
}

}  // namespace azurerender
