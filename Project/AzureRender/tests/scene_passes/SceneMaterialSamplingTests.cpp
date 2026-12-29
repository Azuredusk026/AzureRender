#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "rhi/NullRhi.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/RenderSettings.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

using namespace azurerender;
namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template<class E, class F>
void expect(F operation) {
    try { operation(); } catch (const E&) { return; }
    throw std::runtime_error("Expected operation to fail");
}

void variants() {
    rhi::NullRhi backend;
    RenderContext context;
    context.rhi = &backend;
    SceneMaterialSampling sampling;
    SceneMaterialSampling::Setup setup{};
    setup.frameCount = 2;
    LoadedAsset primary, extra;
    primary.materials.resize(1);
    extra.materials.resize(1);
    auto& m = extra.materials.front();
    m.materialFeatures = MaterialFeatureMirroredCoarseUv;
    m.materialProfileVersion = 2;
    m.alphaMode = AssetAlphaMode::Blend;
    expect<std::invalid_argument>([&]{ sampling.prepare(context, setup, {&primary, &extra}); });
    require(!sampling.needsUv() && !sampling.needsCoverage(), "Failed preparation leaked demand");
    m.alphaMode = AssetAlphaMode::Mask;
    m.coverageTexture.present = true;
    m.coverageTexture.lodPolicy = AssetMaterial::CoverageTexture::LodPolicy::EllipseMajor;
    sampling.prepare(context, setup, {&primary, &extra});
    require(sampling.needsUv() && sampling.needsCoverage() && sampling.needsEllipse(), "Additional demand missing");
    expect<std::logic_error>([&]{ sampling.prepare(context, setup, {&primary}); });
    sampling.beginFrame(1, false, {}, true, false, 0, 0);
    const auto report = sampling.viewDiagnostics(1);
    require(!report.frameEligible && !report.pipelines, "Mirror must keep the original view");
    sampling.reset();
    sampling.prepare(context, setup, {&primary});
    require(!sampling.needsUv() && !sampling.needsCoverage() && !sampling.needsEllipse(), "Demand survived reset");
    rhi::GraphicsPipelineDesc desc;
    const auto original = backend.createGraphicsPipeline(desc);
    desc.depthBiasExact = true;
    expect<std::invalid_argument>([&]{ sampling.prepareReadOnlyDepth(original, desc, false); });
    desc.depthBiasExact = false;
    sampling.prepareReadOnlyDepth(original, desc, false);
    expect<std::logic_error>([&]{ sampling.prepareReadOnlyDepth(original, desc, false); });
    sampling.reset();
    sampling.reset();
    unsigned retired = 0;
    for (const auto& call : backend.calls) if (call.name == "destroyPipeline") ++retired;
    require(retired == 1, "Depth variant must retire exactly once without retiring its original");
    backend.destroyPipeline(original);
}

void preparation(const std::string& shaders, const std::filesystem::path& root) {
    rhi::NullRhi backend;
    RenderContext context;
    context.allocator = &backend.allocator();
    context.rhi = &backend;
    context.bindlessTextures = true;
    context.shaderDirectory = shaders;
    context.rampAtlasPath = (root/"assets_public/toon_ramp_atlas.ppm").string();
    RenderSettings settings;
    settings.faceSdfFeature = settings.showcasePlatformFeature = false;
    context.renderSettings = &settings;
    auto& limits = context.descriptorLimits;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 4096;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 4096;
    limits.maxPerStageResources = 4096;
    for (const auto* letter : {"a", "b"}) {
        const auto id = std::string("surface-") + letter;
        const auto asset = root/"assets_public/texture_sharing"/(std::string("material-") + letter + ".gltf");
        context.scene.resources.push_back({id, asset.string()});
        scene::SceneNodeDesc node;
        node.id = id;
        node.resourceId = id;
        context.scene.nodes.push_back(node);
    }
    context.backgroundPipelinePreparation = true;
    const auto retired = [&] {
        const auto& stats = backend.allocator().statistics();
        require(!stats.liveBuffers && !stats.liveImages, "Abandoned upload or pipeline left live allocations");
    };
    for (unsigned step : {1U, 12U, 0U}) {
        CharacterSceneRenderer renderer;
        if (step) {
            for (unsigned i = 0; i < step; ++i)
                require(!renderer.prepareLoad(context, 0), "Unexpectedly completed a partial material load");
        } else {
            // Completion may race the zero-duration future poll. Unload must drain either state.
            (void)renderer.prepareLoad(context, std::numeric_limits<double>::max());
        }
        renderer.onUnload(context);
        retired();
    }
    CharacterSceneRenderer renderer;
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (!renderer.prepareLoad(context, 0)) {
        require(std::chrono::steady_clock::now() < limit, "Asynchronous material preparation stalled");
        std::this_thread::yield();
    }
    renderer.onUnload(context);
    retired();
}
}

int main(int argc, char** argv) try {
    require(argc == 3, "Expected shader and project directories");
    variants();
    preparation(argv[1], std::filesystem::u8path(argv[2]));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
