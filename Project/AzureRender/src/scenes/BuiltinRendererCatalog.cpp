#include "BuiltinRendererCatalog.hpp"

#ifndef AZURE_OMIT_BLACKHOLE_EXAMPLE
#include "BlackholeSceneRenderer.hpp"
#endif
#include "CharacterSceneRenderer.hpp"
#include "SampleRenderFeatures.hpp"
#include "SampleSceneRenderer.hpp"
#include "render/features/atmosphere/AtmosphereFeature.hpp"
#include "render/features/granular/GranularSurfaceFeature.hpp"
#include "render/features/ocean/FftOceanFeature.hpp"
#include "render/features/strands/MeshStrandsFeature.hpp"
#include "render/features/volumetric_clouds/VolumetricCloudsFeature.hpp"
#include "render/features/water/WaterMediumFeature.hpp"
#include "extensions/RenderPipeline.hpp"
#include "pathtracing/PathTracingSceneRenderer.hpp"

#include <memory>

namespace azurerender {

std::string BuiltinRendererCatalog::documentRendererId(SceneType requested, bool hasResources) {
    if (requested == SceneType::Character || requested == SceneType::Sample)
        return hasResources ? "character" : "sample";
    return sceneTypeName(requested);
}

std::string BuiltinRendererCatalog::documentRendererId(const RenderSettings& settings, bool hasResources) {
    return settings.pipeline ? settings.pipeline->pipelineId : documentRendererId(settings.sceneType, hasResources);
}

std::unique_ptr<ISceneRenderer> BuiltinRendererCatalog::createDocumentPipeline(
    const RenderSettings& settings, const std::string& fallbackId) {
    return settings.pipeline ? createPipeline(*settings.pipeline) : createRegistry().create(fallbackId);
}

ExecutableRenderFeatureRegistry BuiltinRendererCatalog::createFeatureRegistry() {
    ExecutableRenderFeatureRegistry registry;
    registerSampleRenderFeatures(registry);
    registry.registerFactory({"mesh.strands", 1, {"geometry.strands", "transparency.weighted"}, {}},
                             [] { return std::make_unique<MeshStrandsFeature>(); });
    registry.registerFactory({"environment.granular-surface", 1, {"terrain.displacement"}, {}},
                             [] { return std::make_unique<GranularSurfaceFeature>(); });
    registry.registerFactory({"environment.atmosphere",1,{"atmosphere.lighting"},{}}, [] { return std::make_unique<AtmosphereFeature>(); });
    registry.registerFactory({"environment.volumetric-clouds",1,{"clouds.ground-shadow"},{}}, [] { return std::make_unique<VolumetricCloudsFeature>(); });
    registry.registerFactory({"environment.fft-ocean",1,{"ocean.surface"},{}}, [] { return std::make_unique<FftOceanFeature>(); });
    registry.registerFactory({"environment.water-medium",1,{"water.transport"},{}},
                             [] { return std::make_unique<WaterMediumFeature>(); });
    return registry;
}

namespace {
SceneRendererRegistry pipelineCatalog(const std::vector<std::string>* requestedFeatures,
                                      std::vector<RenderPipelineSelection>* options = nullptr) {
    SceneRendererRegistry registry;
    auto add = [&](ExtensionDescriptor descriptor, std::vector<std::string> defaults, auto createBase,
                   std::function<std::unique_ptr<ISceneRenderer>()> legacy = {}) {
        if (options) options->push_back({descriptor.id, defaults});
        RenderPipelineSelection selection{descriptor.id, requestedFeatures ? *requestedFeatures : std::move(defaults)};
        registry.registerFactory(std::move(descriptor), [selection = std::move(selection), createBase,
                                                         legacy = requestedFeatures ? nullptr : std::move(legacy)] {
            if (legacy) return adaptLegacyRenderer(legacy());
            return composeRenderPipeline([&] { return createBase(selection.featureIds); },
                                         BuiltinRendererCatalog::createFeatureRegistry(), selection);
        });
    };
    add({"pathtracing", SceneRendererRegistry::kApiVersion, {"geometry", "progressive", "capture"}, {}}, {},
        [](const auto&) { return std::make_unique<PathTracingSceneRenderer>(); });
    add({"character", SceneRendererRegistry::kApiVersion, {"geometry", "editor", "capture"}, {}}, {},
        [](const auto&) { return std::make_unique<CharacterSceneRenderer>(); });
    add({"character.npr", SceneRendererRegistry::kApiVersion, {"geometry", "editor", "capture", "local-read"}, {}}, {},
        [](const auto&) { return std::make_unique<CharacterSceneRenderer>(true); });
#ifndef AZURE_OMIT_BLACKHOLE_EXAMPLE
    add({"blackhole", SceneRendererRegistry::kApiVersion, {"fullscreen", "temporal", "capture"}, {}}, {},
        [](const auto&) { return std::make_unique<BlackholeSceneRenderer>(); });
#endif
    const auto sampleBase = [](const std::vector<std::string>& features) {
        const bool sky = std::find(features.begin(), features.end(), kSampleWorldSky) != features.end();
        return std::make_unique<SampleSceneRenderer>(sky ? SampleSceneMode::FeatureColor : SampleSceneMode::ClearColor);
    };
    add({"sample", SceneRendererRegistry::kApiVersion, {"sdk-example", "capture"}, {}},
        {kSampleShadowClear, kSampleWorldSky}, sampleBase, [] { return std::make_unique<SampleSceneRenderer>(); });
    add({kSampleFeaturePipeline, SceneRendererRegistry::kApiVersion, {"sdk-example", "capture"}, {}},
        {kSampleShadowClear, kSampleWorldSky}, sampleBase);
    return registry;
}
}  // namespace

std::vector<RenderPipelineSelection> BuiltinRendererCatalog::pipelineDefaults() {
    std::vector<RenderPipelineSelection> options;
    pipelineCatalog(nullptr, &options);
    return options;
}

SceneRendererRegistry BuiltinRendererCatalog::createRegistry() { return pipelineCatalog(nullptr); }

std::unique_ptr<ISceneRenderer> BuiltinRendererCatalog::createPipeline(const RenderPipelineSelection& selection) {
    return pipelineCatalog(&selection.featureIds).create(selection.pipelineId);
}

const std::vector<ShaderFeatureDescriptor>&
BuiltinRendererCatalog::shaderFeatures() {
    static const std::vector<ShaderFeatureDescriptor> features{
        {"character.material", "character", {"mesh.vert", "mesh.frag"}},
        {"character.lighting", "character.npr", {"npr_light.frag", "npr_subpass.frag", "npr_dynamic.frag"}},
        {"character.outline", "character", {"outline.vert", "outline.frag"}},
        {"mesh.strands", "character", {"features/strands/strand_guide.comp", "features/strands/strand_ribbon.vert",
                                        "features/strands/strand_ribbon.frag", "features/strands/strand_resolve.frag"}},
#ifndef AZURE_OMIT_BLACKHOLE_EXAMPLE
        {"blackhole.trace", "blackhole", {"features/fullscreen_triangle.vert", "blackhole.frag"}},
        {"blackhole.temporal", "blackhole", {"blackhole_taa.frag", "blackhole_composite.frag"}},
#endif
        {"pathtracing.integrator", "pathtracing", {"pathtracing.comp", "pathtracing.frag"}},
        {"sample.clear", "sample", {}},
        {kSampleWorldSky, kSampleFeaturePipeline, {"features/fullscreen_triangle.vert", "sky.frag", "sky_material.frag"}},
        {kSampleShadowClear, kSampleFeaturePipeline, {}},
    };
    return features;
}

}  // namespace azurerender
