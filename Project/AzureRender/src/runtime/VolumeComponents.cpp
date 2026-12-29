#include "runtime/VolumeComponents.hpp"
#include <cmath>

namespace azurerender {

void registerBuiltinVolumes(ComponentRegistry& registry) {
    using Lens = ScreenLensSettings;
    using reflection::property;
    auto type = reflection::reflectedType<Lens>("azure.volume.lens", 1, {
        property("rain", "雨滴", &Lens::rain, 0, 1),
        property("ripple", "涟漪", &Lens::ripple, 0, 1),
        property("radius", "模糊半径", &Lens::radius, 0, 12),
        property("focus", "焦距", &Lens::focus, .01, 100000),
        property("range", "清晰范围", &Lens::range, .01, 100000),
        property("weatherFirst", "先处理天气", &Lens::weatherFirst, 0, 1)});
    registerVolumeComponent<Lens>(registry, std::move(type), "镜头体积",
        [](Lens& out, const Lens& source, float weight) {
            const auto valid = [](float v, float lo, float hi) {
                return std::isfinite(v) && v >= lo && v <= hi;
            };
            if (!valid(source.rain, 0, 1) || !valid(source.ripple, 0, 1) ||
                !valid(source.radius, 0, 12) || !valid(source.focus, .01F, 100000) ||
                !valid(source.range, .01F, 100000))
                throw std::invalid_argument("Invalid lens volume settings");
            for (const auto field : {&Lens::rain, &Lens::ripple, &Lens::radius, &Lens::focus, &Lens::range}) {
                const auto target = source.*field;
                auto& value = out.*field;
                value = weight == 1 ? target : value + (target - value) * weight;
            }
            if (weight >= .5F) out.weatherFirst = source.weatherFirst;
        }, &RenderSettings::lens);
}

namespace ecs {
namespace {
struct Entry {
    const PostProcessVolumeComponent* volume;
    Entity entity;
    float weight;
};

bool weaker(const Entry& a, const Entry& b) {
    return a.volume->priority == b.volume->priority ? a.entity > b.entity
                                                   : a.volume->priority < b.volume->priority;
}
} // namespace

bool applyActivePostProcessVolume(const World& world, RenderSettings& settings, double seconds,
                                  float defaultScatter, std::optional<std::array<float, 3>> observer,
                                  const VolumeRules& rules, std::uint32_t volumeMask) {
    const auto* volumes = world.findComponentArray<PostProcessVolumeComponent>();
    if (!volumes || !volumeMask) {
        settings.featureSettings.reset();
        return false;
    }
    for (const auto& [id, rule] : rules)
        if (!rule || rule->typeId() != id)
            throw std::invalid_argument("Invalid volume component: " + id);
    // A full legacy grade can hide a weaker grade but cannot hide unrelated
    // extensions. Keep the no-extension, full-weight path allocation-free.
    Entry base{};
    std::vector<Entry> grades, features;
    for (std::size_t i = 0; i < volumes->dense().size(); ++i) {
        const auto& v = volumes->dense()[i];
        const auto entity = volumes->entities()[i];
        if (!v.enabled || !world.valid(entity) || v.layer >= 32 || !(volumeMask & (1u << v.layer))) continue;
        const Entry entry{&v, entity, volumeInfluence(v, seconds, observer)};
        if (!entry.weight) continue;
        if (std::any_of(rules.begin(), rules.end(), [&](const auto& rule) {
                return rule.second->present(world, entity);
            })) features.push_back(entry);
        if (!v.channelMask) continue;
        if (entry.weight == 1 && v.channelMask == -1 && !v.overrideWhiteBalance &&
            !v.overrideBloomShape && !v.overrideLutContribution) {
            if (!base.volume || weaker(base, entry)) base = entry;
        } else {
            grades.push_back(entry);
        }
    }

    // Resolve into private storage first. A rejected blend leaves the former
    // frame and the caller's authored base intact.
    std::shared_ptr<FeatureSettingsBag> result;
    if (!features.empty()) {
        result = std::make_shared<FeatureSettingsBag>();
        std::sort(features.begin(), features.end(), weaker);
        for (const auto& entry : features)
            for (const auto& rule : rules)
                rule.second->blend(world, entry.entity, entry.weight, settings, *result);
    }
    if (grades.empty()) {
        if (base.volume) blendPostProcessVolume(settings, *base.volume, 1, defaultScatter);
    } else {
        if (base.volume) grades.push_back(base);
        std::sort(grades.begin(), grades.end(), weaker);
        for (const auto& entry : grades)
            blendPostProcessVolume(settings, *entry.volume, entry.weight, defaultScatter);
    }
    if (result)
        for (const auto& rule : rules) rule.second->project(*result, settings);
    settings.featureSettings = std::move(result);
    return base.volume || !grades.empty() || settings.featureSettings;
}

bool applyActivePostProcessVolume(const World& world, RenderSettings& settings, double seconds,
                                  float defaultScatter, std::optional<std::array<float, 3>> observer) {
    return applyActivePostProcessVolume(world, settings, seconds, defaultScatter, observer,
                                        runtimeComponentRegistry().volumeRules(), UINT32_MAX);
}
} // namespace ecs
} // namespace azurerender
