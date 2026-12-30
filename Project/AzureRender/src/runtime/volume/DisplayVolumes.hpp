#pragma once

#include "runtime/volume/Fields.hpp"
#include "render/features/screen_effects/ScreenEffectsSettings.hpp"
namespace azurerender::volume {

template <class T> std::vector<Property> displayControls() {
    std::vector<Property> fields;
    T::controls([&](feature::Control field, auto member, double low, double high) {
        using Value = std::decay_t<decltype(std::declval<T&>().*member)>;
        if constexpr (std::is_same_v<Value, std::array<float, 2>>) {
            fields.push_back(channel(field.name, field.label, member, 0, low, high));
            fields.push_back(channel(field.second, field.secondLabel, member, 1, low, high));
        } else if constexpr (std::is_same_v<Value, std::optional<float>>) {
            fields.push_back(scalar<T>(
                field.name, field.label, -1, high,
                [member](const T& value) { return (value.*member).value_or(-1.F); },
                [member, low](T& out, float value) {
                    if (value == -1)
                        (out.*member).reset();
                    else if (value < low)
                        throw std::invalid_argument("Invalid bloom scatter override");
                    else
                        out.*member = value;
                }));
        } else
            fields.push_back(property(field.name, field.label, member, low, high));
    });
    return fields;
}
// Only the versioned display component knows about the sparse channels
// stored in old levels. Typed rules run after those channels on each entity.
struct LegacyDisplayChannels {
    const ecs::World& world;
    const ecs::VolumeRules& rules;
    const RenderSettings& base;
    float defaultScatter;
    FeatureSettingsBag& pending;

    void blend(const ecs::PostProcessVolumeComponent& layer, ecs::Entity entity, float weight) const {
        const auto edit = [&](auto member) -> auto& {
            using T = std::decay_t<decltype(base.*member)>;
            return pending.getOrAdd(T::kVolumeId, base.*member);
        };
        ecs::blendVolumeChannels(layer, weight, defaultScatter, edit);
        // The first explicit scatter fades from the camera's inherited
        // pyramid spread. Leave an absent override absent on other layers.
        if (const auto* typed = world.tryGet<BloomSettings>(entity);
            typed && typed->scatter && rules.count(BloomSettings::kVolumeId)) {
            auto& bloom = edit(&FeatureDefaults::bloom);
            if (!bloom.scatter) bloom.scatter = defaultScatter;
        }
    }

    void projectMissing(RenderSettings& target) const {
        // A reduced registry can omit either of the two typed rules.
        const auto copy = [&](auto& field) {
            using T = std::decay_t<decltype(field)>;
            if (rules.count(T::kVolumeId)) return;
            if (const auto* value = pending.find<T>()) field = *value;
        };
        copy(target.grade);
        copy(target.bloom);
    }
};

inline void registerDisplay(ComponentRegistry& registry) {
    define<ScreenLensSettings>(registry, "镜头体积", displayControls<ScreenLensSettings>(), &RenderSettings::lens);
    define<BloomSettings>(registry, "泛光体积", displayControls<BloomSettings>(), &RenderSettings::bloom);
    define<GradeSettings>(registry, "调色体积", displayControls<GradeSettings>(), &RenderSettings::grade);
    using Screen = ScreenEffectsSettings;
    define<Screen>(
        registry, "屏幕特效体积",
        {property("blackout", "黑屏转场", &Screen::blackout, 0, 1),
         property("chromatic", "色差", &Screen::chromatic, 0, 1), property("move", "镜头移动", &Screen::move, 0, 1),
         property("glitch", "画面干扰", &Screen::glitch, 0, 1),
         property("signal", "信号失真", &Screen::signal, 0, 1),
         property("frameHold", "定格", &Screen::frameHold, 0, 1), property("noise", "噪点", &Screen::noise, 0, 1),
         property("noiseOpacity", "噪点不透明度", &Screen::noiseOpacity, 0, 1)});
}

} // namespace azurerender::volume
