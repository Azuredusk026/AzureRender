#include "scenes/mesh/MeshAssetLoader.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "scenes/mesh/MeshPrograms.hpp"
#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/ViewFogBindingJson.hpp"
#include "rhi/VulkanRhi.hpp"
#include "scene/RenderComponentSet.hpp"
#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>

namespace azurerender {
bool mesh::MeshAssetLoader::prepare(const RenderContext& context, double budgetMs) try {
    const auto start = std::chrono::steady_clock::now();
    if (state_ == State::Ready) return true;
    if (state_ == State::Failed) throw std::logic_error("Unload the failed view before starting a new load");
    if (state_ == State::Fresh) {
        state_ = State::Loading;
        initializeLoad(context, budgetMs == std::numeric_limits<double>::max());
    }
    do {
        if (loadJobs_.empty()) break;
        auto job = std::move(loadJobs_.front());
        loadJobs_.pop_front();
        job();
    } while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() <
             budgetMs);
    if (!loadJobs_.empty() || !finishPreparedGraphics()) return false;
    data_.inventory.materials.finish();
    pending_.reset();
    state_ = State::Ready;
    return true;
} catch (...) {
    state_ = State::Failed;
    throw;
}

bool mesh::MeshAssetLoader::finishPreparedGraphics() {
    if (!pending_->backgroundPipelinePreparation) return true;
    if (!graphicsPreparation_.valid()) {
        graphicsPreparation_ =
            std::async(std::launch::async, [this, context = *pending_]() mutable {
                const auto start = std::chrono::steady_clock::now();
                // A background loader owns its dispatch pool. Render-thread workers
                // may be recording the main view while this view prepares pipelines.
                std::optional<RecordingWorkerPool> workers;
                if (context.preparationWorkers && dynamic_cast<rhi::VulkanRhi*>(data_.device.rhi)) {
                    const auto available = context.preparationWorkers->recordingThreadCount() - 1;
                    workers.emplace(std::min<std::size_t>(available, 2));
                }
                context.preparationWorkers = workers ? &*workers : nullptr;
                programs_.createGraphicsPipeline(context);
                loadTimings_.pipelinesMs =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            });
    }
    if (graphicsPreparation_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return false;
    graphicsPreparation_.get();
    if (!data_.view.features.depthOnly)
        features_.geometry.initializeMotion(*pending_, data_.reflection.ownedMotion.get());
    frame_.buildSceneState();
    return true;
}

void mesh::MeshAssetLoader::cancel() noexcept {
    if (graphicsPreparation_.valid()) {
        try {
            graphicsPreparation_.get();
        } catch (...) { /* A discarded renderer still owns partial resources. */
        }
    }
    pending_.reset();
    loadJobs_.clear();
    state_ = State::Fresh;
}

bool mesh::MeshAssetLoader::reuse(const RenderContext& context) {
    if (state_ != State::Ready || !context.renderSettings) return false;
    if (!(mesh::MeshFeatureSelection::from(context.rendererProfile) == data_.view.features)) return false;
    if (data_.view.features.shadows && !data_.shadowBinding().matches(context)) return false;
    if (!data_.view.features.depthOnly &&
        (data_.bindings.environmentSource.path != context.environment.path ||
         data_.bindings.environmentSource.projection != context.environment.projection))
        return false;
    const auto& sky = context.renderSettings->sky;
    if (!data_.view.features.depthOnly && sky.material &&
        (!data_.bindings.sky || !data_.bindings.sky->accepts(*sky.material)))
        return false;
    if (!data_.view.features.depthOnly &&
        !data_.surface.referencePass.compatible(mesh::SurfaceResources::referenceDemand(context),
                                                context.referenceObjectVisibilityNumerics))
        return false;
    if (data_.view.features.shadows && !data_.shadows.objectShadowPrepared &&
        std::any_of(context.scene.nodes.begin(), context.scene.nodes.end(),
                    [](const auto& node) { return node.objectShadow && node.objectShadow->enabled; }))
        return false;
    if (data_.view.scene.reflectionProbe.texture != context.scene.reflectionProbe.texture) return false;
    if (data_.view.scene.reflectionProbe.field.has_value() != context.scene.reflectionProbe.field.has_value())
        return false;
    if (data_.view.scene.reflectionProbe.field &&
        data_.view.scene.reflectionProbe.field->gpuRows({1, 1, 0, 0}, false) !=
            context.scene.reflectionProbe.field->gpuRows({1, 1, 0, 0}, false))
        return false;
    if (data_.view.scene.irradianceVolume.asset != context.scene.irradianceVolume.asset ||
        data_.view.scene.irradianceVolume.variants != context.scene.irradianceVolume.variants)
        return false;
    if (nlohmann::json(data_.view.scene.viewFog) != nlohmann::json(context.scene.viewFog)) return false;
    if (context.renderSettings->faceSdfFeature != data_.inventory.faceSdfPrepared ||
        context.renderSettings->showcasePlatformFeature != data_.inventory.platformPrepared)
        return false;
    const scene::ResourceLayout layout(context.scene);
    if (scene::ResourceLayout(data_.view.scene).keys != layout.keys) return false;
    auto identities = layout.identities;
    const auto plane = data_.view.features.reflections ? PlanarReflectionView::select(context.scene) : std::nullopt;
    if (plane != data_.reflection.planarIndex) return false;
    if (plane &&
        context.scene.nodes[*plane].renderComponents->get<scene::PlanarReflector>()->resolutionScale !=
            data_.view.scene.nodes[*plane].renderComponents->get<scene::PlanarReflector>()->resolutionScale)
        return false;
    auto light = data_.view.features.depthOnly ? nullptr : SceneIndirectLight::create(context.scene);
    if (bool(data_.lighting.indirectLight) != bool(light) ||
        (light && light->rows().size() != data_.lighting.indirectLight->rows().size()))
        return false;
    data_.reflection.planarSources.reset(context.scene, plane);
    data_.lighting.indirectLight = std::move(light);
    data_.view.scene = context.scene;
    data_.inventory.loadedResourceMeshKeys = std::move(identities);
    data_.geometry.cachedMeshFrameInfo.clear();
    data_.geometry.cachedNodeLayoutValid = false;
    data_.surface.transparentMeshCacheValid = false;
    ++data_.view.temporalSceneGeneration;
    return true;
}

void mesh::MeshAssetLoader::releaseAssets() {
    data_.geometry.snapshot.reset();
    data_.view.transforms.clear();
    data_.inventory.loadedResourceMeshKeys.clear();
    data_.geometry.cachedMeshFrameInfo.clear();
    data_.geometry.cachedNodeMeshKeys.clear();
    data_.geometry.cachedNodeOrder.clear();
    data_.geometry.cachedNodeVisibility.clear();
    data_.geometry.cachedNodeLayoutValid = false;
    data_.surface.transparentMeshCacheValid = false;
    data_.surface.transparentIndexCountByMesh.clear();
    data_.inventory.loadedAnimations.clear();
    data_.inventory.loadedBindPoses.clear();
    data_.geometry.bindPoseCachedCopies = 0;
    data_.geometry.bindPoseSharedInstances = 0;
    data_.inventory.meshes.resize(1);
    data_.inventory.gpu.reset();
    data_.inventory.materials.clear();
    data_.inventory.emissionTracks.clear();
    for (auto& material : data_.inventory.meshes.front().materials)
        for (auto& prepared : material.preparedPixels)
            prepared.reset();
    data_.inventory.pixels.reset();
    if (data_.bindings.iblPrefilterPipeline != VK_NULL_HANDLE) {
        data_.device.rhi->destroyPipeline(data_.bindings.iblPrefilterPipeline);
        data_.bindings.iblPrefilterPipeline = VK_NULL_HANDLE;
    }
    if (data_.bindings.iblPrefilterPipelineLayout != VK_NULL_HANDLE) {
        data_.device.rhi->destroyPipelineLayout(data_.bindings.iblPrefilterPipelineLayout);
        data_.bindings.iblPrefilterPipelineLayout = VK_NULL_HANDLE;
    }
    if (data_.bindings.iblPrefilterPool != VK_NULL_HANDLE) {
        data_.device.rhi->destroyDescriptorPool(data_.bindings.iblPrefilterPool);
        data_.bindings.iblPrefilterPool = VK_NULL_HANDLE;
    }
    if (data_.bindings.iblPrefilterSetLayout != VK_NULL_HANDLE) {
        data_.device.rhi->destroyDescriptorSetLayout(data_.bindings.iblPrefilterSetLayout);
        data_.bindings.iblPrefilterSetLayout = VK_NULL_HANDLE;
    }
    for (VkImageView view : data_.bindings.environmentPrefilterViews) {
        data_.device.rhi->destroyImageView(view);
    }
    data_.bindings.environmentPrefilterViews.clear();
    if (data_.bindings.environmentBaseMipView != VK_NULL_HANDLE) {
        data_.device.rhi->destroyImageView(data_.bindings.environmentBaseMipView);
        data_.bindings.environmentBaseMipView = VK_NULL_HANDLE;
    }
    data_.device.rhi->destroySampler(data_.bindings.environmentTexture.sampler);
    data_.bindings.environmentCube.reset();
    data_.bindings.probeFieldTexture.reset();
    data_.bindings.probeFieldActive = false;
    data_.device.allocator->destroyBuffer(data_.bindings.probeFieldBuffer);
    data_.bindings.probeFieldBuffer = {};
    data_.lighting.irradianceClipmap.reset();
    data_.lighting.irradianceClipmapActive = false;
    data_.lighting.irradianceClipmapDimensions = {1, 1, 1};
    data_.device.allocator->destroyBuffer(data_.lighting.irradianceBuffer);
    data_.lighting.irradianceBuffer = {};
    data_.lighting.irradianceVolume = {};
    for (auto& buffer : data_.lighting.grids)
        data_.device.allocator->destroyBuffer(buffer);
    data_.lighting.grids.clear();
    data_.lighting.indirectLight.reset();
    data_.lighting.indirectLightOffset = 0;
    data_.lighting.selections.clear();
    data_.lighting.irradianceVariants.clear();
    data_.lighting.activeIrradianceVariant.reset();
    data_.device.rhi->destroyImageView(data_.bindings.environmentTexture.view);
    data_.device.allocator->destroyImage(data_.bindings.environmentTexture.image);
    data_.device.rhi->destroySampler(data_.bindings.toonRampTexture.sampler);
    data_.device.rhi->destroyImageView(data_.bindings.toonRampTexture.view);
    data_.device.allocator->destroyImage(data_.bindings.toonRampTexture.image);
}

} // namespace azurerender
