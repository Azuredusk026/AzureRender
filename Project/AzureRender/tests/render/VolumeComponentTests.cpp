#include "runtime/VolumeComponents.hpp"
#include "render/features/ocean/OceanViewSettings.hpp"
#include "render/features/screen_effects/ScreenEffectsSettings.hpp"
#include "runtime/ScreenEffects.hpp"
#include "runtime/LevelRenderSettings.hpp"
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

void legacyDocuments() {
    for (unsigned version = 1; version <= RenderSettings::kSchemaVersion; ++version) {
        RenderSettings base;
        decodeLevelRenderSettings(base, {{"schemaVersion", version},
                                         {"faceThreshold", .75},
                                         {"exposure", -1.25},
                                         {"bloomStrength", .625},
                                         {"lensRain", .5},
                                         {"layeredLight", .25}});
        check(base.grade.exposureEv == -1.25F && base.faceSdf.threshold == .75F && base.lens.rain == .5F &&
                  base.bloom.strength == .625F && base.layered.light == .25F,
              "Legacy feature fields changed");
        const auto document = encodeLevelRenderSettings(base);
        check(document.at("schemaVersion") == 20 && !document.contains("featureSettings"),
              "Transient values persisted");
        check(!document.contains("faceMirror") && !document.contains("faceShadowColor"),
              "Default settings expanded previous level files");
        RenderSettings copy;
        copy.featureSettings = std::make_shared<const FeatureSettingsBag>();
        decodeLevelRenderSettings(copy, Json::parse(document.dump()));
        check(!copy.featureSettings, "Readback retained a previous camera snapshot");
        check(encodeLevelRenderSettings(copy) == document, "Legacy feature values changed after save and reload");
        rejected([&] { decodeLevelRenderSettings(copy, {{"schemaVersion", 21}, {"bloomStrength", 0}}); },
                 "Unsupported");
        check(encodeLevelRenderSettings(copy) == document, "Rejected migration mutated a view");
    }
    RenderSettings film;
    decodeLevelRenderSettings(film, {{"sceneLinearGrade", true}, {"sceneTint", {.25, 1, 2}}});
    const auto filmJson = encodeLevelRenderSettings(film);
    check(film.grade.sceneLinear && film.grade.sceneTint[0] == .25F &&
              filmJson.at("sceneLinearGrade") == true && filmJson.at("sceneTint")[2] == 2, "Scene grade roundtrip");
    rejected([&] { decodeLevelRenderSettings(film, {{"sceneLinearGrade", 1}}); }, "sceneLinearGrade");
    rejected([&] { decodeLevelRenderSettings(film, {{"sceneTint", {1, 1}}}); }, "sceneTint");
    RenderSettings face;
    const Json edit{{"faceMirror", true}, {"noseShadow", .125}, {"jawShadow", .25},
                    {"faceShadowColor", {.125, .25, .5, .75}}};
    decodeLevelRenderSettings(face, edit);
    const auto saved = encodeLevelRenderSettings(face);
    for (const auto& [key, value] : edit.items())
        check(saved.at(key) == value, "Face controls dropped on save");
    RenderSettings loaded;
    decodeLevelRenderSettings(loaded, Json::parse(saved.dump()));
    check(loaded.faceSdf.mirrorHorizontal && loaded.faceSdf.noseShadowStrength == .125F &&
              loaded.faceSdf.jawShadowStrength == .25F && loaded.faceSdf.shadowColor == face.faceSdf.shadowColor,
          "Face controls dropped on load");
    rejected([&] { decodeLevelRenderSettings(loaded, {{"faceMirror", false},
                                                     {"faceShadowColor", {1, 0, 0, 1, 0}}}); },
             "faceShadowColor");
    check(encodeLevelRenderSettings(loaded) == saved, "Invalid face controls changed a view");
    RenderSettings sampling;
    check(!encodeLevelRenderSettings(sampling).contains("shadowFilter"), "Inherited filter became explicit");
    for (unsigned value = 0; value <= 5; ++value) {
        decodeLevelRenderSettings(sampling, {{"shadowFilter", value}});
        check(encodeLevelRenderSettings(sampling).at("shadowFilter") == value, "Filter selection did not round trip");
    }
    for (const Json& invalid : Json::array({-1, 6, 1.5, true, "nearest", nullptr}))
        rejected([&] { decodeLevelRenderSettings(sampling, {{"shadowFilter", invalid}}); }, "shadowFilter");
    check(sampling.shadow.filter == MainLightShadowFilter::Tent7, "Invalid filter changed the active camera");
    RenderSettings initial;
    initial.grade.lut.asset = "preserve-lut";
    check(migrateRenderSettings(initial, 13).grade.lut.asset.empty() &&
              migrateRenderSettings(initial, 14).grade.lut.asset == "preserve-lut",
          "LUT migration threshold changed");
}

void sparseLegacyChannels() {
    auto registry = makeRuntimeComponentRegistry();
    registry.seal();
    for (const auto channel : {Volume::Exposure, Volume::Threshold}) {
        ecs::World world;
        const auto id = world.createEntity();
        registry.install(Volume::kTypeId, world, id, envelope(Volume::kTypeId, {
            {"enabled", true}, {"channelMask", static_cast<int>(channel)}}));
        registry.install(ScreenLensSettings::kVolumeId, world, id,
                         envelope(ScreenLensSettings::kVolumeId, {{"rain", .75}}));
        RenderSettings view;
        view.grade.exposureEv = 1.25F;
        view.bloom.threshold = 2.F;
        ecs::applyActivePostProcessVolume(world, view, 0, .5F, std::nullopt, registry.volumeRules(), UINT32_MAX);
        const auto* bag = view.featureSettings.get();
        check(bag && bag->find<ScreenLensSettings>() && view.lens.rain == .75F,
              "Typed volume lost its layer");
        if (channel == Volume::Exposure)
            check(bag->find<GradeSettings>() && !bag->find<BloomSettings>() && view.bloom.threshold == 2.F &&
                      view.grade.exposureEv == 0.F, "A legacy grade installed a bloom override");
        else
            check(bag->find<BloomSettings>() && !bag->find<GradeSettings>() && view.grade.exposureEv == 1.25F &&
                      view.bloom.threshold == 1.05F, "A legacy bloom installed a grade override");
    }
}

void bloomEnergyAndSparseRegistry() {
    for (bool wasOn : {false, true}) for (bool on : {false, true}) {
        for (float weight : {0.F, .25F, .5F, .75F, 1.F}) {
            BloomSettings authored;
            authored.enabled = wasOn;
            authored.strength = 1.5F;
            BloomSettings to;
            to.enabled = on;
            to.strength = .5F;
            Volume legacy;
            legacy.channelMask = Volume::Energy;
            legacy.bloomEnabled = on;
            legacy.bloomStrength = to.strength;
            auto typed = authored;
            typed.blendFrom(to, weight);
            auto flat = authored;
            ecs::blendBloomChannels(flat, legacy, weight, .75F);
            const auto expectedEnergy = (wasOn ? 1.5F : 0.F) * (1 - weight) + (on ? .5F : 0.F) * weight;
            check(flat.enabled == typed.enabled && flat.strength == typed.strength &&
                  (typed.enabled ? typed.strength : 0.F) == expectedEnergy, "Bloom energy changed across formats");
            if (weight == 0.F || weight == 1.F)
                check(typed.strength == (weight ? to.strength : authored.strength),
                      "A disabled endpoint lost its editable strength");
        }
    }

    // An application may only register the lens extension. Legacy channels
    // still project onto the camera. Unregistered typed data must stay absent.
    auto registry = makeRuntimeComponentRegistry();
    registry.seal();
    ecs::World world;
    const auto entity = world.createEntity();
    registry.install(Volume::kTypeId, world, entity, envelope(Volume::kTypeId,
        {{"enabled", true}, {"channelMask", Volume::Exposure | Volume::Threshold},
         {"exposureEv", 2}, {"bloomThreshold", 3}, {"weight", .5}}));
    registry.install(lens, world, entity, envelope(lens, {{"rain", .5}}));
    registry.install(BloomSettings::kVolumeId, world, entity,
                     envelope(BloomSettings::kVolumeId, {{"scatter", 1}, {"threshold", 4}}));
    const auto& all = registry.volumeRules();
    const ecs::VolumeRules limited{{lens, all.at(lens)}};
    RenderSettings view;
    view.bloom.threshold = 1;
    auto full = view;
    auto local = view;
    local.bloom.scatter = .5F;
    const auto apply = [&](RenderSettings& target, const auto& rules) {
        check(ecs::applyActivePostProcessVolume(world, target, 0, .25F, std::nullopt, rules, UINT32_MAX) &&
              target.featureSettings && target.grade.exposureEv == 1 && target.lens.rain == .25F,
              "Sparse registry lost the legacy projection");
    };
    apply(view, limited);
    apply(full, all);
    apply(local, all);
    check(!view.bloom.scatter && view.bloom.threshold == 2 && full.bloom.threshold == 3 &&
          full.bloom.scatter == .625F && local.bloom.scatter == .75F,
          "Typed override ignored the scatter inheritance or legacy priority");
    const auto* grade = view.featureSettings->find<GradeSettings>();
    const auto* bloom = view.featureSettings->find<BloomSettings>();
    check(grade && grade->exposureEv == 1 && bloom && bloom->threshold == 2 && !bloom->scatter,
          "Legacy projections and the frozen camera diverged");
}

void builtinVolumes() {
    auto registry = makeRuntimeComponentRegistry();
    registry.seal();
    ecs::World world;
    const auto layer = world.createEntity();
    const auto lower = world.createEntity();
    const auto upper = world.createEntity();
    const auto add = [&](const char* id, Json fields) {
        registry.install(id, world, layer, envelope(id, std::move(fields)));
    };
    add(Volume::kTypeId, {{"enabled", true}, {"priority", 2}, {"channelMask", 0}, {"weight", .5}, {"layer", 1}});
    add(BloomSettings::kVolumeId, {{"threshold", 4}, {"scatter", .75}, {"enabled", false}});
    add(GradeSettings::kVolumeId, {{"exposureEv", 3}, {"temperature", 20}, {"fringeGreen", .02}, {"toneCurve", 1},
                                    {"sceneLinear", true}, {"sceneTint", {.5, 1, 1.5}}});
    add(ScreenLensSettings::kVolumeId, {{"rain", .5}});
    add(FaceSdfSettings::kVolumeId, {{"mirrorHorizontal", true}, {"threshold", .25}, {"shadowA", 0}});
    add(Layered2DSettings::kVolumeId, {{"view", 4}, {"weather", .25}});
    add(OceanViewSettings::kVolumeId, {{"foamScale", 2}, {"roughnessBias", -.5}, {"reflectionScale", .5}});
    add(ScreenEffectsSettings::kVolumeId, {{"noiseOpacity", .5}, {"glitch", false}});
    const auto legacy = [&](ecs::Entity id, int priority, int ev, float weight) {
        registry.install(Volume::kTypeId, world, id,
                         envelope(Volume::kTypeId, {{"enabled", true},
                                                    {"priority", priority},
                                                    {"channelMask", static_cast<int>(Volume::Exposure)},
                                                    {"exposureEv", ev},
                                                    {"weight", weight},
                                                    {"layer", 0}}));
    };
    legacy(lower, 1, 1, 1);
    legacy(upper, 3, 0, .5F);
    ecs::World reopened;
    const auto another = reopened.createEntity();
    for (const auto id : {Volume::kTypeId, BloomSettings::kVolumeId, GradeSettings::kVolumeId,
                          FaceSdfSettings::kVolumeId, ScreenLensSettings::kVolumeId, Layered2DSettings::kVolumeId,
                          OceanViewSettings::kVolumeId, ScreenEffectsSettings::kVolumeId}) {
        const auto bytes = registry.encode(id, world, layer).dump();
        registry.install(id, reopened, another, Json::parse(bytes));
        check(registry.encode(id, reopened, another).dump() == bytes, "Built-in volume changed on disk");
    }
    auto sample = [&](std::uint32_t mask) {
        RenderSettings out;
        out.grade.lut.asset = "keep-loaded";
        out.grade.sourceJitterPixels = {.25F, -.25F};
        out.bloom.strength = .5F;
        out.bloom.threshold = 2.F;
        check(ecs::applyActivePostProcessVolume(world, out, 0, .25F, std::nullopt, registry.volumeRules(), mask),
              "No matching volume");
        return out;
    };
    const auto mixed = sample(3);
    const auto* bag = mixed.featureSettings.get();
    check(bag && bag->find<GradeSettings>() && bag->find<BloomSettings>() && bag->find<ScreenLensSettings>() &&
              bag->find<Layered2DSettings>() && bag->find<FaceSdfSettings>() && bag->find<OceanViewSettings>() &&
              bag->find<ScreenEffectsSettings>(),
          "Missing feature projection");
    check(mixed.grade.exposureEv == 1 && bag->find<GradeSettings>()->exposureEv == 1 &&
              mixed.grade.whiteBalance[0] == 10 && mixed.grade.lensDispersion[0] == .01F &&
              mixed.grade.toneCurve == ToneCurve::Neutral && mixed.grade.sourceJitterPixels[0] == .25F &&
              mixed.grade.sceneLinear && mixed.grade.sceneTint[0] == .75F &&
              mixed.grade.lut.asset == "keep-loaded",
          "Mixed legacy and typed grade order or resource ownership");
    check(mixed.bloom.enabled && mixed.bloom.strength == .25F && mixed.bloom.threshold == 3 &&
              mixed.bloom.scatter == .5F && mixed.lens.rain == .25F,
          "Bloom energy, inherited scatter or lens was lost");
    check(mixed.faceSdf.threshold == .375F && mixed.faceSdf.mirrorHorizontal &&
              mixed.faceSdf.shadowColor[3] == .275F && mixed.layered.view == 4 && mixed.layered.weather == .625F,
          "Face and layer controls did not reach the view");
    OceanSurfaceComponent surface;
    bag->find<OceanViewSettings>()->apply(surface);
    check(surface.foamCoverage == 1.5F && surface.skyReflectionStrength == .75F &&
              surface.surfaceRoughness == .025F,
          "Ocean did not consume bounded camera controls");
    game::ScreenGlitch glitch;
    glitch.cameraActive = true;
    world.componentArray<game::ScreenGlitch>().insert(layer, glitch);
    ScreenEffectResolver effects;
    const auto filtered = effects.snapshot(&world, nullptr, 0, bag);
    check(!filtered.glitch && filtered.noiseOpacity == .25F &&
              effects.snapshot(&world, nullptr, 0).glitch.has_value() &&
              effects.snapshot(nullptr, nullptr, 0, bag).noiseOpacity == 0,
          "Disabled overlay leaked a camera request");
    world.componentArray<game::ScreenNoise>().insert(layer, game::ScreenNoise{.5F, .5F, "missing"});
    FeatureSettingsBag disabled;
    auto& options = disabled.getOrAdd(ScreenEffectsSettings::kVolumeId, ScreenEffectsSettings{});
    options.noise = false;
    options.noiseOpacity = .8F;
    check(effects.snapshot(&world, nullptr, 0, &disabled).noiseOpacity == 0,
          "Disabled noise resolved a timeline or left a static layer");
    bool missing = false;
    try { (void)effects.snapshot(&world, nullptr, 0, bag); }
    catch (const std::logic_error&) { missing = true; }
    check(missing, "A second camera lost the enabled noise timeline");
    const auto other = sample(1);
    check(!other.featureSettings && other.grade.exposureEv == .5F && !other.bloom.scatter &&
              bag->find<GradeSettings>()->exposureEv == 1,
          "Volume mask or prior camera isolation changed");
    rejected(
        [&] {
            registry.validate(BloomSettings::kVolumeId, envelope(BloomSettings::kVolumeId, {{"scatter", -.5}}));
        },
        "scatter");
    rejected(
        [&] {
            registry.validate(FaceSdfSettings::kVolumeId, envelope(FaceSdfSettings::kVolumeId, {{"shadowG", 2}}));
        },
        "outside");
    const auto before = mixed.featureSettings;
    auto rejectedView = mixed;
    world.tryGet<Layered2DSettings>(layer)->view = 90;
    rejected(
        [&] {
            ecs::applyActivePostProcessVolume(world, rejectedView, 0, .25F, std::nullopt, registry.volumeRules(),
                                              3);
        },
        "2D layer");
    check(rejectedView.featureSettings == before && rejectedView.grade.exposureEv == 1 &&
              rejectedView.layered.view == 4,
          "Failed camera blend published a partial view");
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
    legacyDocuments();
    sparseLegacyChannels();
    bloomEnergyAndSparseRegistry();
    builtinVolumes();
    resolve();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
