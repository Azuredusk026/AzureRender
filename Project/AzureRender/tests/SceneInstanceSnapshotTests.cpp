#include "render/SceneInstanceSnapshot.hpp"
#include "render/RenderSettings.hpp"
#include "render/FeatureSettingsBag.hpp"
#include "render/sky/SkyMaterial.hpp"
#include "render/IndexedIndirect.hpp"
#include "rhi/NullRhi.hpp"
#include <array>
#include <iostream>
#include <limits>
#include <type_traits>

using namespace azurerender;

namespace {
void checkIndirectCommands() {
    const auto buffer = reinterpret_cast<VkBuffer>(std::uintptr_t{1});
    const auto check = [&](std::vector<std::uint32_t> slots, std::uint32_t limit, VkDeviceSize base,
                           std::vector<std::string> expected) {
        rhi::NullCommandRecorder recorder;
        const auto calls = recordIndexedIndirect(recorder, buffer, base, static_cast<std::uint32_t>(slots.size()),
                                                 limit, [&](auto i) { return slots.at(i); });
        if (calls != expected.size() || recorder.calls.size() != calls)
            throw std::runtime_error("Indirect draw counts must match the recorded command count");
        for (std::size_t i = 0; i < expected.size(); ++i) {
            if (recorder.calls[i].name != "drawIndexedIndirect" || recorder.calls[i].detail != expected[i])
                throw std::runtime_error("Unexpected indirect draw region or stride");
        }
    };
    check({}, 1, 0, {});
    check({1, 3, 5, 7, 9}, 2, 40, {"2 @60 stride 40", "2 @140 stride 40", "1 @220 stride 20"});
    check({8, 6, 4}, 1, 0, {"1 @160 stride 20", "1 @120 stride 20", "1 @80 stride 20"});
    check({0, 2, 4, 8, 7, 6, 7}, 16, 0,
          {"3 @0 stride 40", "1 @160 stride 20", "1 @140 stride 20", "2 @120 stride 20"});
    check({0, 0, 300000000}, 3, 0, {"1 @0 stride 20", "1 @0 stride 20", "1 @6000000000 stride 20"});
    IndirectCommandMap mapping{{0, 2, 4}, {0, 1, 2, UINT32_MAX, 3, 4}};
    if (!mapping.complete(0, 3, 0) || mapping.complete(0, 3, 1) || !mapping.complete(2, 1, 1))
        throw std::runtime_error("Conservative draws require every source slot in the opacity run");
    try {
        (void)mapping.slot(0, 2);
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error("Primitive lookup escaped into the next instance");
}

SceneInstanceSnapshot sample() {
    SceneInstanceSnapshot frame;
    frame.instances.resize(1);
    frame.instances[0].meshKey = 7;
    frame.visibleIndices = {0};
    frame.visibleSpans = {{7, 0, 1}};
    frame.transparentOffsets = {0};
    frame.buffers.vertices.resize(8);
    frame.buffers.indices.resize(8);
    return frame;
}

template <class Edit> void reject(const char* reason, Edit edit) {
    auto frame = sample();
    edit(frame);
    try {
        (void)std::move(frame).freeze();
    } catch (const std::logic_error&) {
        return;
    }
    throw std::runtime_error(reason);
}

void checkDrawPolicy() {
    static_assert(sizeof(SceneDrawPolicy) < sizeof(RenderSettings));
    RenderSettings camera;
    camera.sceneLightingEnabled = true;
    camera.characterPresentation.backgroundEnabled = camera.characterPresentation.platformEnabled = false;
    camera.silhouetteOutlineEnabled = false;
    camera.antiAliasing = 2;
    camera.morphWeights = {.9F, .4F};
    camera.outline.silhouetteWidthPixels = 1.25F;
    camera.diagnosticView = 3;
    camera.renderPath = RenderSettings::RenderPath::Subpasses;
    camera.screenSpaceReflection.enabled = true;
    camera.screenSpaceReflection.strength = 0.F;
    camera.featureSettings = std::make_shared<FeatureSettingsBag>();
    camera.sky.material = std::make_shared<SkyMaterial>();
    std::weak_ptr<const FeatureSettingsBag> overrides = camera.featureSettings;
    std::weak_ptr<const SkyMaterial> sky = camera.sky.material;
    const auto draw = [&](unsigned isolation, bool specular) {
        return SceneDrawPolicy::resolve(camera, MainLightShadowFilter::Bilinear, isolation, 5, specular);
    };
    if (!draw(0, true).reflectionRequested || draw(0, true).reflectionColor ||
        draw(0, true).shadowFilter != MainLightShadowFilter::Bilinear)
        throw std::runtime_error("A zero-strength reflection must not demand a scene color copy");
    camera.screenSpaceReflection.strength = .5F;
    camera.shadow.filter = MainLightShadowFilter::Tent7;
    if (draw(0, false).reflectionColor || draw(3, true).reflectionColor || !draw(6, true).reflectionColor)
        throw std::runtime_error("Reflection isolation and per-view effect controls");
    auto snapshot = sample();
    snapshot.draw = draw(0, true);
    const auto frozen = std::move(snapshot).freeze();
    camera = {};
    const auto& saved = frozen->draw;
    if (sky.expired() || !overrides.expired() || !saved.reflectionColor || !saved.sceneLightingEnabled ||
        saved.silhouetteOutlineEnabled || saved.platformEnabled || saved.backgroundEnabled ||
        saved.antiAliasing != 2 || saved.diagnosticView != 3 || saved.outlineWidthPixels != 1.25F ||
        saved.morphWeights[0] != .9F || saved.morphWeights[1] != .4F ||
        saved.shadowFilter != MainLightShadowFilter::Tent7 ||
        saved.renderPath != static_cast<std::uint32_t>(RenderSettings::RenderPath::Subpasses))
        throw std::runtime_error("Draw snapshot must pin the sky and release unrelated volume settings");
    std::cout << "RenderSettings " << sizeof(RenderSettings) << " draw policy " << sizeof(SceneDrawPolicy)
              << " instance snapshot " << sizeof(SceneInstanceSnapshot) << " bytes\n";
}

void checkEmissionRuns() {
    SceneInstanceSnapshot frame;
    frame.nodeWorldOpacities = {{1.F}, {.6F}, {.6F}, {.6F}, {1.F}, {1.F}, {1.F}, {1.F}, {1.F}, {1.F}};
    auto& gains = frame.emissionGains;
    gains.bind(0, 3, 2.F);
    gains.bind(2, 3, 0.F);
    gains.bind(3, 3, 0.F);
    gains.bind(4, 3, 0.F);
    gains.bind(5, 3, .25F);
    gains.bind(6, 3, 1.F);
    gains.bind(8, 3, .25F);
    gains.bind(9, 3, 3.F);
    gains.bind(2, 4, 4.F);
    gains.validate(10);
    using Rows = std::vector<std::array<float, 4>>;
    const auto capture = [&](unsigned slot, bool color) {
        Rows rows;
        frame.forEachMaterialRun(0, slot, 1, 8, color, [&](const auto& run, const auto& emission) {
            rows.push_back({float(run.firstInstance), float(run.instanceCount), run.opacity, emission.gain});
        });
        return rows;
    };
    if (capture(3, true) != Rows{{1, 1, .6F, 1}, {2, 2, .6F, 0}, {4, 1, 1, 0}, {5, 1, 1, .25F},
                                 {6, 2, 1, 1}, {8, 1, 1, .25F}} ||
        capture(4, true) != Rows{{1, 1, .6F, 1}, {2, 1, .6F, 4}, {3, 1, .6F, 1}, {4, 5, 1, 1}} ||
        capture(3, false) != Rows{{1, 3, .6F, 1}, {4, 5, 1, 1}} || capture(5, true) != capture(3, false))
        throw std::runtime_error("Emission must preserve instance order, opacity, depth and unrelated slots");
    frame.nodeWorldOpacities.clear();
    if (capture(4, true) != Rows{{1, 1, 1, 1}, {2, 1, 1, 4}, {3, 6, 1, 1}})
        throw std::runtime_error("Emission requires no separate opacity track");
    gains.bind(3, 6, 1.F, std::array{1.F, 0.F, 0.F});
    gains.bind(4, 6, 1.F, std::array{1.F, 0.F, 0.F});
    gains.bind(5, 6, 1.F, std::array{0.F, 0.F, 1.F});
    if (gains.at(5, 6).tint != std::array{0.F, 0.F, 1.F} || gains.at(5, 3).gain != .25F ||
        gains.at(1, 6).tint || !(gains.at(5, 13) == MaterialEmissionValue{}))
        throw std::runtime_error("Reflected draws need the same per-instance values as the main view");
    Rows tints;
    frame.forEachMaterialRun(0, 6, 1, 8, true, [&](const auto& run, const auto& emission) {
        const auto rgb = emission.tint.value_or(std::array{1.F, 1.F, 1.F});
        tints.push_back({float(run.firstInstance), float(run.instanceCount), rgb[0], rgb[2]});
    });
    if (tints != Rows{{1, 2, 1, 1}, {3, 2, 1, 0}, {5, 1, 0, 1}, {6, 3, 1, 1}} ||
        capture(6, false) != Rows{{1, 8, 1, 1}})
        throw std::runtime_error("Only adjacent matching colors share a beauty draw and depth stays batched");
    for (float bad : {-.1F, 1.1F, std::numeric_limits<float>::quiet_NaN()}) {
        try { gains.bind(7, 6, 1.F, std::array{0.F, bad, 0.F}); }
        catch (const std::invalid_argument&) { continue; }
        throw std::runtime_error("Invalid tint accepted");
    }
    const auto rejectBind = [&](unsigned slot, float gain) {
        try {
            gains.bind(2, slot, gain);
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Invalid or duplicate emission accepted");
    };
    rejectBind(3, 1.F);
    reject("Unknown emission instance", [](auto& f) { f.emissionGains.bind(1, 2, 1.F); });
    for (float value : {-.1F, 32.1F, std::numeric_limits<float>::quiet_NaN()})
        rejectBind(5, value);
}

void checkPublication() {
    auto source = sample();
    source.gizmo.selectedPrimitive = 3;
    source.gizmo.translation = {20, 0, 0};
    source.nodeWorldOpacities = {{.4F, 1.F}};
    source.emissionGains.bind(0, 2, .75F);
    auto& buffers = source.buffers;
    buffers.vertexColors.assign(8, reinterpret_cast<VkBuffer>(std::uintptr_t{3}));
    buffers.outlineMaskImage = reinterpret_cast<VkImage>(std::uintptr_t{1});
    buffers.outlineMaskFramebuffer = reinterpret_cast<VkFramebuffer>(std::uintptr_t{2});
    buffers.outlineMaskExtent = {256, 192};
    buffers.outlineMaskTiles = {0};
    auto copy = source;
    const auto* instanceStorage = copy.instances.data();
    const auto frozen = std::move(copy).freeze();
    static_assert(std::is_const_v<std::remove_reference_t<decltype(*frozen)>>);
    source.instances[0].meshKey = 9;
    source.visibleIndices.clear();
    source.gizmo = {};
    source.nodeWorldOpacities[0][0] = 0;
    source.emissionGains = {};
    float frozenGain = 0.F;
    frozen->forEachMaterialRun(0, 2, 0, 1, true, [&](const auto&, const auto& e) { frozenGain = e.gain; });
    buffers.outlineMaskTiles[0] = 9;
    buffers.vertexColors[7] = VK_NULL_HANDLE;
    if (frozenGain != .75F || frozen->instances.data() != instanceStorage || frozen->instances[0].meshKey != 7 ||
        frozen->visibleIndices.at(0) != 0 || frozen->gizmo.selectedPrimitive != 3 ||
        frozen->gizmo.translation[0] != 20 || frozen->nodeWorldOpacities[0][0] != .4F ||
        frozen->buffers.outlineMaskTiles[0] != 0 ||
        frozen->buffers.vertexColors[7] != reinterpret_cast<VkBuffer>(std::uintptr_t{3}))
        throw std::runtime_error("Publication must transfer storage and keep all frame inputs independent");
}
} // namespace

int main() try {
    checkDrawPolicy();
    checkIndirectCommands();
    checkEmissionRuns();
    checkPublication();
    reject("Missing mesh buffers", [](auto& frame) { frame.buffers = {}; });
    reject("Missing colors", [](auto& frame) { frame.buffers.vertexColors.resize(7); });
    reject("Missing mask target",
           [](auto& frame) { frame.buffers.outlineMaskImage = reinterpret_cast<VkImage>(std::uintptr_t{1}); });
    for (float value : {-.1F, 1.1F, std::numeric_limits<float>::quiet_NaN()})
        reject("Invalid opacity", [value](auto& frame) { frame.nodeWorldOpacities = {{value}}; });
    reject("Missing instance", [](auto& frame) { frame.nodeWorldOpacities = {{1}, {1}}; });
    reject("Invalid draw span", [](auto& frame) { frame.visibleSpans = {{7, 0, 2}}; });
    reject("Empty draw span", [](auto& frame) { frame.visibleSpans = {{7, 1, 0}}; });
    reject("Wrong cascade mesh", [](auto& frame) { frame.shadowViewSpans = {{{6, 0, 1}}}; });
    reject("Indirect device limit", [](auto& frame) { frame.buffers.maxDrawIndirectCount = 0; });
    reject("Conservative table outside storage", [](auto& frame) {
        frame.buffers.conservativeIndirect = reinterpret_cast<VkBuffer>(std::uintptr_t{1});
        frame.buffers.conservative = {{1}, {0}};
    });
    std::cout << "Scene instance publication and validation passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
