#include "render/OffscreenView.hpp"

#include <limits>

namespace azurerender::detail {
bool OffscreenView::prepare(decltype(RenderContext::preparedMeshes) meshes, double budgetMs,
                            bool backgroundPipelines, SceneViewPreparation* shared) {
    if (loaded) return true;
    auto input = context;
    input.preparedMeshes=meshes;
    input.sceneViewPreparation = shared;
    input.backgroundPipelinePreparation |= backgroundPipelines;
    if (!preparationStarted) {
        if (!shared && budgetMs < std::numeric_limits<double>::max() &&
            descriptor.textureUploadBytesPerFrame) {
            auto local = std::make_unique<SceneViewPreparation>();
            auto textures = local->textures(*input.allocator, *input.rhi);
            if (textures->beginStreaming(descriptor.textureUploadBytesPerFrame))
                preparation = std::move(local);
            if (preparation && !meshes && descriptor.rendererId == "character" &&
                !input.scene.resources.empty()) {
                std::vector<std::string> paths;
                for (const auto& resource : input.scene.resources) paths.push_back(resource.path);
                meshPrewarm = std::make_unique<GltfPrewarm>(std::move(paths));
            }
        }
        preparationStarted = true;
    }
    if (preparation) input.sceneViewPreparation = preparation.get();
    if (meshPrewarm) {
        input.preparedMeshes = meshPrewarm->poll();
        if (!input.preparedMeshes) return false;
    }
    if (!rendererReady) rendererReady = renderer->prepareLoad(input, budgetMs);
    if (preparation) {
        const auto textures = preparation->textures(*input.allocator, *input.rhi);
        std::size_t bytes = 0;
        const bool ready = textures->pumpStreaming(rendererReady, bytes);
        uploadFrames += bytes != 0;
        peakUploadBytes = std::max(peakUploadBytes, bytes);
        uploadedBytes += bytes;
        if (!ready) return false;
        meshPrewarm.reset();
        preparation.reset();
    }
    if (!rendererReady) return false;
    loaded = true;
    return true;
}
} // namespace azurerender::detail
