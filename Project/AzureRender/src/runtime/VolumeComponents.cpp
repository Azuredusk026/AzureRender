#include "runtime/VolumeComponents.hpp"
#include "runtime/volume/DisplayVolumes.hpp"
#include "runtime/volume/SurfaceVolumes.hpp"
#include <algorithm>
#include <vector>

namespace azurerender {

void registerBuiltinVolumes(ComponentRegistry& registry) {
    volume::registerDisplay(registry);
    volume::registerSurfaces(registry);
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
    // A lone legacy volume needs neither a settings bag nor a sort.
    Entry first{};
    std::vector<Entry> active;
    bool extended = false;
    for (std::size_t i = 0; i < volumes->dense().size(); ++i) {
        const auto& v = volumes->dense()[i];
        const auto entity = volumes->entities()[i];
        if (!v.enabled || !world.valid(entity) || v.layer >= 32 || !(volumeMask & (1u << v.layer))) continue;
        const Entry entry{&v, entity, volumeInfluence(v, seconds, observer)};
        if (!entry.weight) continue;
        const bool typed = std::any_of(rules.begin(), rules.end(), [&](const auto& rule) {
            return rule.second->present(world, entity);
        });
        if (!typed && !v.channelMask) continue;
        extended |= typed;
        if (!first.volume) first = entry;
        else active.push_back(entry);
    }
    if (!extended && active.empty()) {
        if (first.volume) blendPostProcessVolume(settings, *first.volume, first.weight, defaultScatter);
        settings.featureSettings.reset();
        return first.volume != nullptr;
    }

    active.push_back(first);
    std::sort(active.begin(), active.end(), weaker);
    if (!extended) {
        for (const auto& e : active) blendPostProcessVolume(settings, *e.volume, e.weight, defaultScatter);
        settings.featureSettings.reset();
        return true;
    }

    // Legacy channels and typed components share priority, falloff and time.
    // The typed values win ties on the same entity. Resolve privately so a
    // failed extension cannot publish a partial camera or mutate another view.
    auto result = std::make_shared<FeatureSettingsBag>();
    const volume::LegacyDisplayChannels channels{world, rules, settings, defaultScatter, *result};
    for (const auto& e : active) {
        channels.blend(*e.volume, e.entity, e.weight);
        for (const auto& rule : rules)
            rule.second->blend(world, e.entity, e.weight, settings, *result);
    }
    RenderSettings next = settings;
    channels.projectMissing(next);
    for (const auto& rule : rules) rule.second->project(*result, next);
    next.featureSettings = std::move(result);
    settings = std::move(next);
    return true;
}

bool applyActivePostProcessVolume(const World& world, RenderSettings& settings, double seconds,
                                  float defaultScatter, std::optional<std::array<float, 3>> observer) {
    return applyActivePostProcessVolume(world, settings, seconds, defaultScatter, observer,
                                        runtimeComponentRegistry().volumeRules(), UINT32_MAX);
}
} // namespace ecs
} // namespace azurerender
