#include "runtime/VolumeComponents.hpp"
#include <cmath>
#include <iostream>
#include <limits>

namespace {
using namespace azurerender;
using Volume = ecs::PostProcessVolumeComponent;
constexpr auto lens = "azure.volume.lens";
constexpr auto grain = "test.grain";

struct Grain {
    float amount = .25F;
    bool enabled = false;
};

void check(bool condition, const char* error) {
    if (!condition) throw std::runtime_error(error);
}

template<class Action>
void rejected(Action action, std::string_view why) {
    try { action(); }
    catch (const std::exception& error) {
        check(std::string_view(error.what()).find(why) != std::string_view::npos, error.what());
        return;
    }
    throw std::runtime_error("Missing rejection: " + std::string(why));
}

void installGrain(ComponentRegistry& registry, std::string id = grain) {
    registerVolumeComponent<Grain>(registry,
        reflection::reflectedType<Grain>(std::move(id), 1, {
            reflection::property("amount", "强度", &Grain::amount, 0, 1),
            reflection::property("enabled", "启用", &Grain::enabled, 0, 1)}),
        "颗粒", [](Grain& out, const Grain& source, float weight) {
            if (!std::isfinite(source.amount)) throw std::invalid_argument("Invalid grain");
            out.amount += (source.amount - out.amount) * weight;
            if (weight >= .5F) out.enabled = source.enabled;
        });
}

Json envelope(const char* id, Json data) {
    return {{"type", id}, {"version", 1}, {"data", std::move(data)}};
}

void resolve() {
    auto registry = makeRuntimeComponentRegistry();
    installGrain(registry);
    rejected([&] { installGrain(registry); }, "Duplicate");
    rejected([&] { installGrain(registry, "test.grain-alias"); }, "Duplicate");
    check(registry.defaults(grain).at("data").at("amount") == .25, "Default was not registered");
    auto invalid = envelope(grain, {{"amount", 2}});
    rejected([&] { registry.validate(grain, invalid); }, "outside");
    invalid["version"] = 2;
    rejected([&] { registry.validate(grain, invalid); }, "version");
    rejected([&] { registry.validateComposition({{grain, registry.defaults(grain)}}); },
             "test.grain: missing component azure.post-process");
    registry.validateComposition({{grain, registry.defaults(grain)}, {lens, registry.defaults(lens)},
                                  {Volume::kTypeId, registry.defaults(Volume::kTypeId)}});
    rejected([&] {
        registerVolumeComponent<Grain>(registry, reflection::reflectedType<Grain>("test.empty", 1, {}),
                                       "无混合规则", {});
    }, "Missing volume blend rule");
    rejected([&] { registry.validate(Volume::kTypeId, envelope(Volume::kTypeId, {{"layer", 32}})); }, "outside");
    registry.seal();
    rejected([&] { installGrain(registry, "sealed"); }, "sealed");

    ecs::World world;
    const auto low = world.createEntity(), high = world.createEntity(), grade = world.createEntity();
    registry.install(Volume::kTypeId, world, low, envelope(Volume::kTypeId,
        {{"enabled", true}, {"priority", 1}, {"channelMask", 0}, {"layer", 1}}));
    registry.install(grain, world, low, envelope(grain, {{"amount", .5}, {"enabled", true}}));
    registry.install(Volume::kTypeId, world, high, envelope(Volume::kTypeId,
        {{"enabled", true}, {"priority", 2}, {"channelMask", 0}, {"weight", .5},
         {"startSeconds", 1}, {"shape", 2}, {"radius", 2}, {"layer", 31}}));
    registry.install(grain, world, high, envelope(grain, {{"amount", 1}, {"enabled", false}}));
    registry.install(lens, world, high, envelope(lens, {{"rain", 1}, {"weatherFirst", true}}));
    registry.install(Volume::kTypeId, world, grade, envelope(Volume::kTypeId,
        {{"enabled", true}, {"priority", 3}, {"exposureEv", 2}}));
    const auto sample = [&](const ecs::World& scene, double seconds, std::uint32_t mask, float x = 0.F) {
        RenderSettings out;
        out.lens.rain = .25F;
        out.grade.exposureEv = -1;
        ecs::applyActivePostProcessVolume(scene, out, seconds, .6F, std::array<float, 3>{x, 0, 0},
                                          registry.volumeRules(), mask);
        return out;
    };
    auto combined = sample(world, 2, UINT32_MAX);
    const auto* noise = combined.featureSettings ? combined.featureSettings->find<Grain>(grain) : nullptr;
    check(noise && noise->amount == .75F && !noise->enabled && combined.grade.exposureEv == 2 &&
          combined.lens.rain == .625F && combined.lens.weatherFirst, "Priority, weight or typed projection lost");
    rejected([&] { (void)combined.featureSettings->find<Grain>(lens); }, "type mismatch");
    auto spatial = sample(world, 2, 1u << 31, 2.5F);
    check(spatial.grade.exposureEv == -1 && spatial.featureSettings &&
          spatial.featureSettings->find<Grain>(grain)->amount == .4375F &&
          !spatial.lens.weatherFirst, "Spatial falloff must mix with registered defaults");
    check(!sample(world, 0, 1u << 31).featureSettings && !sample(world, 2, 0).featureSettings &&
          !sample(world, 2, 1u << 31, 4).featureSettings, "Time, layer and bounds must filter features");
    check(noise->amount == .75F, "A second camera mutated an earlier frame");

    ecs::World reopened;
    const auto entity = reopened.createEntity();
    for (auto id : {Volume::kTypeId, grain, lens}) {
        const auto bytes = registry.encode(id, world, high).dump();
        registry.install(id, reopened, entity, Json::parse(bytes));
        check(registry.encode(id, reopened, entity).dump() == bytes, "Authored volume did not round-trip");
    }
    const auto replay = sample(reopened, 2, UINT32_MAX);
    check(replay.featureSettings && replay.featureSettings->find<Grain>(grain)->amount == .625F,
          "Reopened feature lost its registered initial value");
    reopened.tryGet<Grain>(entity)->amount = std::numeric_limits<float>::quiet_NaN();
    const auto previous = combined.featureSettings;
    rejected([&] {
        ecs::applyActivePostProcessVolume(reopened, combined, 2, .6F, std::array<float, 3>{},
                                          ecs::VolumeRules{{grain, nullptr}}, UINT32_MAX);
    }, "Invalid volume component");
    rejected([&] {
        ecs::applyActivePostProcessVolume(reopened, combined, 2, .6F, std::array<float, 3>{},
                                          registry.volumeRules(), UINT32_MAX);
    }, "Invalid grain");
    check(combined.featureSettings == previous, "Failed blend partially changed the active settings");
    reopened.tryGet<Grain>(entity)->amount = .75F;
    reopened.tryGet<ScreenLensSettings>(entity)->rain = std::numeric_limits<float>::infinity();
    rejected([&] {
        ecs::applyActivePostProcessVolume(reopened, combined, 2, .6F, std::array<float, 3>{},
                                          registry.volumeRules(), UINT32_MAX);
    }, "Invalid lens");
    check(combined.featureSettings == previous && combined.lens.rain == .625F,
          "Runtime lens mutation bypassed validation");
    reopened.clear();
    check(!ecs::applyActivePostProcessVolume(reopened, combined) && !combined.featureSettings,
          "Removing a volume left a stale feature in the next frame");
}
} // namespace

int main() try {
    resolve();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
