#include "scenes/mesh/ShadowFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshLighting.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"
#include "render/RenderMath.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace azurerender {
void ShadowFeature::bindInstances() {
    std::unordered_map<std::string, const ecs::ObjectShadowComponent*> settings;
    for (const auto& node : view_.scene.nodes)
        if (node.objectShadow && node.objectShadow->enabled) settings.emplace(node.id, &*node.objectShadow);
    std::vector<ObjectShadowInput> inputs;
    for (const auto& instance : skin_.sceneInstances) {
        const auto found = settings.find(instance.nodeId);
        if (found != settings.end()) inputs.push_back({*found->second, instance.model, instance.sourceIndex});
    }
    if (!inputs.empty() && !shadows_.objectShadowPrepared)
        throw std::runtime_error(
            "Object shadow layout is unavailable; reload the scene with a supported resource profile");
    shadows_.objectShadowPages =
        buildObjectShadowFrame(inputs, internal::scaleVector(view_.frameCharacterLight, -1.F)).pages;
    // An enabled shadow component on a light-only node opts this spot into the
    // same frame-owned atlas. Resolve after clustering, including light budget cuts.
    if (!settings.empty() && !skin_.sceneInstances.empty()) {
        std::unordered_map<std::uint64_t, const ecs::ObjectShadowComponent*> spots;
        for (const auto& source : view_.scene.lights) {
            if (!source.enabled || source.shape.type != LightKind::Spot || !settings.count(source.nodeId)) continue;
            const auto node = std::find_if(view_.scene.nodes.begin(), view_.scene.nodes.end(),
                                           [&](const auto& item) { return item.id == source.nodeId; });
            if (node != view_.scene.nodes.end() && node->resourceId.empty())
                spots.emplace(mesh::MeshLighting::stableSceneLightId(source.id), settings.at(source.nodeId));
        }
        if (!spots.empty()) {
            if (!shadows_.objectShadowPrepared || SceneReferenceDepthPass::active(surface_.referenceCamera).objects)
                throw std::runtime_error("Spotlight shadows require an available scene object atlas");
            const auto& lights = lighting_.frameLights.lights();
            for (std::size_t i = 0; i < lights.size(); ++i) {
                const auto found = spots.find(lights[i].stableId);
                if (found == spots.end()) continue;
                auto& gpu = lighting_.packedLights.at(i);
                local_shadows::append(shadows_.objectShadowPages, lights[i], *found->second, gpu);
                std::memcpy(static_cast<char*>(lighting_.lightBuffers[view_.currentFrame].mapped) + i * sizeof(gpu),
                            &gpu, sizeof(gpu));
            }
        }
    }
    if (!shadows_.objectShadowPrepared) return;
    const bool materialVisibility = SceneReferenceDepthPass::active(surface_.referenceCamera).objects;
    auto& bound = surface_.visibilityBound[view_.currentFrame];
    if (bound != materialVisibility) {
        const auto slot = static_cast<unsigned>(view_.currentFrame);
        SceneDescriptorWriter::updateVisibility(
            *device_.rhi, bindings_.descriptors, slot,
            {materialVisibility ? surface_.referencePass.objectView(slot) : inventory_.materials.fallback().view,
             materialVisibility ? surface_.referencePass.targets().objectIdView(slot)
                                : surface_.referenceObjectIdFallbackView},
            materialVisibility, bound);
    }
    if (SceneReferenceDepthPass::active(surface_.referenceCamera).objects && !shadows_.objectShadowPages.empty()) {
        SceneReferenceObjectShadowRasterArray raster{};
        bool active = false;
        for (auto& page : shadows_.objectShadowPages) {
            if (const auto parameters = sceneReferenceObjectShadowRaster(*surface_.referenceCamera, page)) {
                raster[page.page] = *parameters;
                page.referenceRaster = true;
                active = true;
            }
        }
        if (active) {
            auto& uniform = bindings_.uniformBuffers[view_.currentFrame];
            constexpr auto offset = sizeof(mesh::UniformBufferObject);
            if (uniform.size < offset + sizeof(raster))
                throw std::logic_error("Reference object raster uniforms were not prepared");
            std::memcpy(static_cast<char*>(uniform.mapped) + offset, raster.data(), sizeof(raster));
            device_.allocator->flush(uniform, offset, sizeof(raster));
        }
    }
    shadows_.objectAtlas->prepare(shadows_.objectShadowMaxDimension, shadows_.objectShadowPages,
                                  materialVisibility);
    shadows_.bounds[view_.currentFrame]->writeObjectPages(shadows_.objectShadowPages);
    const auto view = shadows_.objectAtlas->view() ? shadows_.objectAtlas->view() : shadows_.imageView;
    auto& atlas = shadows_.objectShadowBoundViews[view_.currentFrame];
    if (atlas != view)
        SceneDescriptorWriter::updateAtlas(*device_.rhi, bindings_.descriptors, view_.currentFrame, view, atlas);
    shadows_.objectAtlas->collect(shadows_.objectShadowBoundViews);
}

} // namespace azurerender
